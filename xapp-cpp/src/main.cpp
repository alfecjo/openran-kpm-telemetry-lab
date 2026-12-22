#include <memory>
#include <iostream>
#include <string>
#include <sstream>
#include <iomanip>
#include <mutex>
#include <chrono>
#include <cstring>
#include <cstdlib>
#include <unistd.h>
#include <curl/curl.h>

extern "C" {
#include "e42_xapp_api.h"
#include "time_now_us.h"
}

namespace {

constexpr uint64_t REPORT_PERIOD_MS = 1000;
constexpr double SLA_MIN_DL_KBPS = 6.00;
constexpr const char* BACKEND_URL = "http://localhost:8080/api/v1/telemetry";

std::mutex g_mtx;

struct UeKpmSnapshot {
    uint64_t ue_id = 0;
    double dl_kbps = 0.0;
    double ul_kbps = 0.0;
    bool has_dl = false;
    bool has_ul = false;
};

void post_telemetry_json(const std::string& json_payload) {
    CURL* curl = curl_easy_init();
    if (!curl) return;

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Content-Type: application/json");

    curl_easy_setopt(curl, CURLOPT_URL, BACKEND_URL);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, json_payload.c_str());
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 500L);

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        std::cout << "   [HTTP] Backend offline (" << curl_easy_strerror(res)
                  << ") - Payload pronto para envio.\n";
    } else {
        long http_code = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
        std::cout << "   [HTTP] Enviado para Spring Boot -> Status: " << http_code << "\n";
    }

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
}

void evaluate_and_dispatch(const UeKpmSnapshot& snap, int64_t latency_us) {
    if (!snap.has_dl && !snap.has_ul) return;

    bool is_degraded = (snap.has_dl && snap.dl_kbps < SLA_MIN_DL_KBPS);
    std::string status = is_degraded ? "DEGRADED" : "HEALTHY";
    std::string recommendation = is_degraded
        ? "Throughput DL abaixo do SLA (" + std::to_string(SLA_MIN_DL_KBPS) + " kbps). Verificar alocacao de PRBs ou interferencia RF."
        : "Enlace 5G operando dentro dos parametros nominais de QoS.";

    auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();

    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2)
        << "{"
        << "\"timestampMs\":" << now_ms << ","
        << "\"ueId\":" << snap.ue_id << ","
        << "\"throughputDlKbps\":" << snap.dl_kbps << ","
        << "\"throughputUlKbps\":" << snap.ul_kbps << ","
        << "\"e2LatencyUs\":" << latency_us << ","
        << "\"slaThresholdKbps\":" << SLA_MIN_DL_KBPS << ","
        << "\"status\":\"" << status << "\","
        << "\"recommendation\":\"" << recommendation << "\""
        << "}";

    std::cout << "\n[xApp-KPM] UE=" << snap.ue_id
              << " | DL=" << std::fixed << std::setprecision(2) << snap.dl_kbps << " kbps"
              << " | UL=" << snap.ul_kbps << " kbps"
              << " | Latencia E2=" << latency_us << " us"
              << " | Status=[" << status << "]\n";
    if (is_degraded) {
        std::cout << "   [ALERTA SLA] " << recommendation << "\n";
    }

    post_telemetry_json(oss.str());
}

void parse_kpm_format_1(const kpm_ind_msg_format_1_t* msg_frm_1, UeKpmSnapshot& snap) {
    for (size_t j = 0; j < msg_frm_1->meas_data_lst_len; j++) {
        const meas_data_lst_t& data_item = msg_frm_1->meas_data_lst[j];
        for (size_t i = 0; i < msg_frm_1->meas_info_lst_len; i++) {
            const meas_info_format_1_lst_t& info_item = msg_frm_1->meas_info_lst[i];
            if (info_item.meas_type.type != meas_type_t::NAME_MEAS_TYPE) continue;

            std::string meas_name(reinterpret_cast<const char*>(info_item.meas_type.name.buf),
                                  info_item.meas_type.name.len);

            for (size_t z = 0; z < info_item.label_info_lst_len; z++) {
                const meas_record_lst_t& rec = data_item.meas_record_lst[i + z];
                double val = (rec.value == REAL_MEAS_VALUE) ? rec.real_val :
                             (rec.value == INTEGER_MEAS_VALUE) ? static_cast<double>(rec.int_val) : 0.0;

                if (meas_name == "DRB.UEThpDl") {
                    snap.dl_kbps = val;
                    snap.has_dl = true;
                } else if (meas_name == "DRB.UEThpUl") {
                    snap.ul_kbps = val;
                    snap.has_ul = true;
                }
            }
        }
    }
}

void sm_cb_kpm(sm_ag_if_rd_t const* rd) {
    if (!rd || rd->type != INDICATION_MSG_AGENT_IF_ANS_V0 || rd->ind.type != KPM_STATS_V3_0) return;

    const kpm_ind_data_t* ind = &rd->ind.kpm.ind;
    int64_t now = time_now_us();
    int64_t start_us = ind->hdr.kpm_ric_ind_hdr_format_1.collectStartTime;
    int64_t latency_us = now - start_us;

    std::lock_guard<std::mutex> lock(g_mtx);

    if (ind->msg.type == FORMAT_1_INDICATION_MESSAGE) {
        UeKpmSnapshot snap{};
        parse_kpm_format_1(&ind->msg.frm_1, snap);
        evaluate_and_dispatch(snap, latency_us);
    } else if (ind->msg.type == FORMAT_3_INDICATION_MESSAGE) {
        const kpm_ind_msg_format_3_t* msg = &ind->msg.frm_3;
        for (size_t i = 0; i < msg->ue_meas_report_lst_len; i++) {
            UeKpmSnapshot snap{};
            const ue_id_e2sm_t& ue = msg->meas_report_per_ue[i].ue_meas_report_lst;
            if (ue.type == GNB_UE_ID_E2SM) {
                snap.ue_id = ue.gnb.amf_ue_ngap_id;
            }
            parse_kpm_format_1(&msg->meas_report_per_ue[i].ind_msg_format_1, snap);
            evaluate_and_dispatch(snap, latency_us);
        }
    }
}

kpm_act_def_format_1_t fill_act_def_frm_1(const ric_report_style_item_t* report_item) {
    kpm_act_def_format_1_t ad_frm_1{};
    size_t sz = report_item->meas_info_for_action_lst_len;
    ad_frm_1.meas_info_lst_len = sz;
    ad_frm_1.meas_info_lst = static_cast<meas_info_format_1_lst_t*>(
        calloc(sz, sizeof(meas_info_format_1_lst_t)));

    for (size_t i = 0; i < sz; i++) {
        auto* item = &ad_frm_1.meas_info_lst[i];
        item->meas_type.type = meas_type_t::NAME_MEAS_TYPE;
        item->meas_type.name = copy_byte_array(report_item->meas_info_for_action_lst[i].name);
        item->label_info_lst_len = 1;
        item->label_info_lst = static_cast<label_info_lst_t*>(calloc(1, sizeof(label_info_lst_t)));
        item->label_info_lst[0].noLabel = static_cast<enum_value_e*>(calloc(1, sizeof(enum_value_e)));
        *item->label_info_lst[0].noLabel = TRUE_ENUM_VALUE;
    }

    ad_frm_1.gran_period_ms = REPORT_PERIOD_MS;
    return ad_frm_1;
}

kpm_sub_data_t build_kpm_subscription(const ric_report_style_item_t* report_item) {
    kpm_sub_data_t kpm_sub{};
    kpm_sub.ev_trg_def.type = FORMAT_1_RIC_EVENT_TRIGGER;
    kpm_sub.ev_trg_def.kpm_ric_event_trigger_format_1.report_period_ms = REPORT_PERIOD_MS;

    kpm_sub.sz_ad = 1;
    kpm_sub.ad = static_cast<kpm_act_def_t*>(calloc(1, sizeof(kpm_act_def_t)));

    if (report_item->report_style_type == STYLE_1_RIC_SERVICE_REPORT) {
        kpm_sub.ad->type = FORMAT_1_ACTION_DEFINITION;
        kpm_sub.ad->frm_1 = fill_act_def_frm_1(report_item);
    } else if (report_item->report_style_type == STYLE_4_RIC_SERVICE_REPORT) {
        kpm_sub.ad->type = FORMAT_4_ACTION_DEFINITION;
        kpm_sub.ad->frm_4.matching_cond_lst_len = 1;
        kpm_sub.ad->frm_4.matching_cond_lst = static_cast<matching_condition_format_4_lst_t*>(
            calloc(1, sizeof(matching_condition_format_4_lst_t)));

        auto& test_info = kpm_sub.ad->frm_4.matching_cond_lst[0].test_info_lst;
        test_info.test_cond_type = S_NSSAI_TEST_COND_TYPE;
        test_info.S_NSSAI = TRUE_TEST_COND_TYPE;
        test_info.test_cond = static_cast<test_cond_e*>(calloc(1, sizeof(test_cond_e)));
        *test_info.test_cond = EQUAL_TEST_COND;
        test_info.test_cond_value = static_cast<test_cond_value_t*>(calloc(1, sizeof(test_cond_value_t)));
        test_info.test_cond_value->type = OCTET_STRING_TEST_COND_VALUE;
        test_info.test_cond_value->octet_string_value = static_cast<byte_array_t*>(calloc(1, sizeof(byte_array_t)));
        test_info.test_cond_value->octet_string_value->len = 1;
        test_info.test_cond_value->octet_string_value->buf = static_cast<uint8_t*>(calloc(1, sizeof(uint8_t)));
        test_info.test_cond_value->octet_string_value->buf[0] = 1;

        kpm_sub.ad->frm_4.action_def_format_1 = fill_act_def_frm_1(report_item);
    }
    return kpm_sub;
}

} // namespace

int main(int argc, char* argv[]) {
    curl_global_init(CURL_GLOBAL_DEFAULT);

    fr_args_t args = init_fr_args(argc, argv);
    init_xapp_api(&args);
    sleep(1);

    e2_node_arr_xapp_t nodes = e2_nodes_xapp_api();
    std::unique_ptr<e2_node_arr_xapp_t, decltype(&free_e2_node_arr_xapp)> nodes_guard(&nodes, free_e2_node_arr_xapp);

    if (nodes.len == 0) {
        std::cerr << "[Erro] Nenhum no E2 conectado ao Near-RT RIC.\n";
        return 1;
    }

    std::cout << "=== xApp Throughput & SLA Monitor (C++17) Iniciado ===\n";
    std::cout << "Nos E2 conectados: " << nodes.len << " | Limiar SLA DL: " << SLA_MIN_DL_KBPS << " kbps\n";

    constexpr int KPM_RAN_FUNCTION_ID = 2;

    for (size_t i = 0; i < nodes.len; ++i) {
        e2_node_connected_xapp_t* n = &nodes.n[i];
        for (size_t idx = 0; idx < n->len_rf; ++idx) {
            if (n->rf[idx].id != KPM_RAN_FUNCTION_ID) continue;

            const auto& kpm_def = n->rf[idx].defn.kpm;
            for (size_t j = 0; j < kpm_def.sz_ric_report_style_list; ++j) {
                const auto* report_item = &kpm_def.ric_report_style_list[j];
                auto style = report_item->report_style_type;

                if (style != STYLE_1_RIC_SERVICE_REPORT && style != STYLE_4_RIC_SERVICE_REPORT) {
                    continue;
                }

                kpm_sub_data_t kpm_sub = build_kpm_subscription(report_item);
                sm_ans_xapp_t ans = report_sm_xapp_api(&n->id, KPM_RAN_FUNCTION_ID, &kpm_sub, sm_cb_kpm);
                if (ans.success) {
                    std::cout << "[E2-SUB] Assinatura E2SM-KPM ativa (Report Style " << (style + 1) << ")\n";
                }
                free_kpm_sub_data(&kpm_sub);
                }
                }
                }
                xapp_wait_end_api();
                while (!try_stop_xapp_api()) {
                usleep(1000);
                }
                curl_global_cleanup();
                return 0;
                }