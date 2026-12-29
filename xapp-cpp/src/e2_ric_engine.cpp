#include "e2_ric_engine.hpp"

#include "app_config.hpp"
#include "cell_state.hpp"
#include "http_outbox.hpp"
#include "json_utils.hpp"
#include "kpm_telemetry.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

extern "C" {
#include "e42_xapp_api.h"
#include "sm/rc_sm/ie/ir/ran_param_list.h"
#include "time_now_us.h"
}

namespace {

enum rc_ctrl_service_style_1_local_e {
  QoS_flow_mapping_configuration_7_6_2_1 = 2,
};

enum qos_flow_mapping_conf_local_e {
  DRB_ID_8_4_2_2 = 1,
  LIST_OF_QOS_FLOWS_MOD_IN_DRB_8_4_2_2 = 2,
  QOS_FLOW_ITEM_8_4_2_2 = 3,
  QOS_FLOW_ID_8_4_2_2 = 4,
  QOS_FLOW_MAPPING_IND_8_4_2_2 = 5,
};

struct ActiveE2Node {
  bool valid{false};
  global_e2_node_id_t id{};
  bool supports_rc_style_1{false};
};

ActiveE2Node g_active_node;
std::mutex g_rc_mtx;

struct PendingVerification {
  std::string action_id;
  std::string correlation_id;
  uint64_t ue_id{0};
  std::string trigger_reason;
  std::string action_type;
  std::string payload_sent;
  std::string request_status;
  double before_dl_kbps{0.0};
  double before_ul_kbps{0.0};
  int64_t created_at_ms{0};
  uint32_t samples_remaining{0};
  bool is_rollback{false};
};

struct UeControlContext {
  int prb_step{0};
  uint32_t consecutive_healthy{0};
  uint32_t consecutive_degraded{0};
  int64_t cooldown_until_ms{0};
  std::optional<PendingVerification> pending_verify;
};

std::map<uint64_t, UeControlContext> g_ue_ctrl_map;

static seq_ran_param_t make_rc_int_param(uint32_t id, int64_t val) {
  seq_ran_param_t p{};
  p.ran_param_id = id;
  p.ran_param_val.type = ELEMENT_KEY_FLAG_FALSE_RAN_PARAMETER_VAL_TYPE;
  p.ran_param_val.flag_false = static_cast<ran_parameter_value_t *>(
      calloc(1, sizeof(ran_parameter_value_t)));
  p.ran_param_val.flag_false->type = INTEGER_RAN_PARAMETER_VALUE;
  p.ran_param_val.flag_false->int_ran = val;
  return p;
}

static seq_ran_param_t make_rc_oct_param(uint32_t id,
                                         const std::vector<uint8_t> &bytes) {
  seq_ran_param_t p{};
  p.ran_param_id = id;
  p.ran_param_val.type = ELEMENT_KEY_FLAG_FALSE_RAN_PARAMETER_VAL_TYPE;
  p.ran_param_val.flag_false = static_cast<ran_parameter_value_t *>(
      calloc(1, sizeof(ran_parameter_value_t)));
  p.ran_param_val.flag_false->type = OCTET_STRING_RAN_PARAMETER_VALUE;
  p.ran_param_val.flag_false->octet_str_ran.len = bytes.size();
  p.ran_param_val.flag_false->octet_str_ran.buf =
      static_cast<uint8_t *>(calloc(bytes.size(), sizeof(uint8_t)));
  std::memcpy(p.ran_param_val.flag_false->octet_str_ran.buf, bytes.data(),
              bytes.size());
  return p;
}

static seq_ran_param_t
make_rc_struct_param(uint32_t id, std::vector<seq_ran_param_t> fields) {
  seq_ran_param_t p{};
  p.ran_param_id = id;
  p.ran_param_val.type = STRUCTURE_RAN_PARAMETER_VAL_TYPE;
  p.ran_param_val.strct =
      static_cast<ran_param_struct_t *>(calloc(1, sizeof(ran_param_struct_t)));
  p.ran_param_val.strct->sz_ran_param_struct = fields.size();
  p.ran_param_val.strct->ran_param_struct = static_cast<seq_ran_param_t *>(
      calloc(fields.size(), sizeof(seq_ran_param_t)));
  for (size_t i = 0; i < fields.size(); ++i) {
    p.ran_param_val.strct->ran_param_struct[i] = fields[i];
  }
  return p;
}

static seq_ran_param_t
make_rc_list_param(uint32_t id, std::vector<seq_ran_param_t> item_fields) {
  seq_ran_param_t p{};
  p.ran_param_id = id;
  p.ran_param_val.type = LIST_RAN_PARAMETER_VAL_TYPE;
  p.ran_param_val.lst =
      static_cast<ran_param_list_t *>(calloc(1, sizeof(ran_param_list_t)));
  p.ran_param_val.lst->sz_lst_ran_param = 1;
  p.ran_param_val.lst->lst_ran_param =
      static_cast<lst_ran_param_t *>(calloc(1, sizeof(lst_ran_param_t)));
  p.ran_param_val.lst->lst_ran_param[0].ran_param_struct.sz_ran_param_struct =
      item_fields.size();
  p.ran_param_val.lst->lst_ran_param[0].ran_param_struct.ran_param_struct =
      static_cast<seq_ran_param_t *>(
          calloc(item_fields.size(), sizeof(seq_ran_param_t)));
  for (size_t i = 0; i < item_fields.size(); ++i) {
    p.ran_param_val.lst->lst_ran_param[0].ran_param_struct.ran_param_struct[i] =
        item_fields[i];
  }
  return p;
}

rc_ctrl_req_data_t *build_rc_prb_quota_ctrl_req(const ue_id_e2sm_t *target_ue,
                                                int64_t min_prb_pct,
                                                int64_t max_prb_pct,
                                                int64_t ded_prb_pct) {
  auto *ctrl_req =
      static_cast<rc_ctrl_req_data_t *>(calloc(1, sizeof(rc_ctrl_req_data_t)));

  ctrl_req->hdr.format = FORMAT_1_E2SM_RC_CTRL_HDR;
  ctrl_req->hdr.frmt_1.ric_style_type = 2;
  ctrl_req->hdr.frmt_1.ctrl_act_id = 6;
  if (target_ue != nullptr) {
    if (target_ue->type == GNB_DU_UE_ID_E2SM) {
      ctrl_req->hdr.frmt_1.ue_id = cp_ue_id_e2sm(target_ue);
    } else if (target_ue->type == GNB_UE_ID_E2SM) {
      ctrl_req->hdr.frmt_1.ue_id.type = GNB_DU_UE_ID_E2SM;
      uint64_t f1ap_id = (target_ue->gnb.gnb_cu_ue_f1ap_lst != nullptr)
                             ? *(target_ue->gnb.gnb_cu_ue_f1ap_lst)
                             : ((target_ue->gnb.amf_ue_ngap_id > 0)
                                    ? target_ue->gnb.amf_ue_ngap_id
                                    : 1);
      ctrl_req->hdr.frmt_1.ue_id.gnb_du.gnb_cu_ue_f1ap = f1ap_id;
    } else {
      ctrl_req->hdr.frmt_1.ue_id.type = GNB_DU_UE_ID_E2SM;
      ctrl_req->hdr.frmt_1.ue_id.gnb_du.gnb_cu_ue_f1ap = 1;
    }
  }

  seq_ran_param_t sst_param = make_rc_oct_param(9, {0x01});
  seq_ran_param_t snssai_param = make_rc_struct_param(8, {sst_param});
  seq_ran_param_t plmn_param = make_rc_oct_param(7, {0x00, 0xF1, 0x10});

  seq_ran_param_t member_struct =
      make_rc_struct_param(6, {plmn_param, snssai_param});
  seq_ran_param_t member_list = make_rc_list_param(5, {member_struct});
  seq_ran_param_t rrm_policy = make_rc_struct_param(3, {member_list});

  seq_ran_param_t min_prb = make_rc_int_param(11, min_prb_pct);
  seq_ran_param_t max_prb = make_rc_int_param(12, max_prb_pct);
  seq_ran_param_t ded_prb = make_rc_int_param(13, ded_prb_pct);

  seq_ran_param_t ratio_group =
      make_rc_struct_param(2, {rrm_policy, min_prb, max_prb, ded_prb});
  seq_ran_param_t ratio_list = make_rc_list_param(1, {ratio_group});

  ctrl_req->msg.format = FORMAT_1_E2SM_RC_CTRL_MSG;
  ctrl_req->msg.frmt_1.sz_ran_param = 1;
  ctrl_req->msg.frmt_1.ran_param =
      static_cast<seq_ran_param_t *>(calloc(1, sizeof(seq_ran_param_t)));
  ctrl_req->msg.frmt_1.ran_param[0] = ratio_list;

  return ctrl_req;
}


void enqueue_control_action_audit(
    const std::string &action_id, const std::string &correlation_id,
    uint64_t ue_id, const std::string &trigger_reason,
    const std::string &action_type, const std::string &payload_sent,
    const std::string &request_status, const std::string &execution_result,
    const std::string &before_json, const std::string &after_json,
    int64_t created_at_ms, std::optional<int64_t> completed_at_ms) {

  const std::string Q(1, 34);
  std::string exec_json =
      execution_result.empty() ? "null" : (Q + execution_result + Q);
  std::string after_val =
      after_json.empty() ? "null" : (Q + xapp::escape_json(after_json) + Q);
  std::string comp_val =
      completed_at_ms.has_value() ? std::to_string(*completed_at_ms) : "null";

  std::ostringstream oss;
  oss << "{" << Q << "actionId" << Q << ":" << Q << action_id << Q << "," << Q
      << "correlationId" << Q << ":" << Q << xapp::escape_json(correlation_id)
      << Q << "," << Q << "ueId" << Q << ":" << ue_id << "," << Q << "cellId"
      << Q << ":" << Q << xapp::escape_json(xapp::g_cfg.source_node_id) << Q
      << "," << Q << "policyId" << Q << ":" << Q
      << xapp::escape_json(xapp::g_cfg.active_policy_name) << Q << "," << Q
      << "triggerReason" << Q << ":" << Q << xapp::escape_json(trigger_reason)
      << Q << "," << Q << "actionType" << Q << ":" << Q
      << xapp::escape_json(action_type) << Q << "," << Q << "payloadSent" << Q
      << ":" << Q << xapp::escape_json(payload_sent) << Q << "," << Q
      << "requestStatus" << Q << ":" << Q << request_status << Q << "," << Q
      << "executionResult" << Q << ":" << exec_json << "," << Q
      << "beforeMetricsJson" << Q << ":" << Q << xapp::escape_json(before_json)
      << Q << "," << Q << "afterMetricsJson" << Q << ":" << after_val << ","
      << Q << "createdAtMs" << Q << ":" << created_at_ms << "," << Q
      << "completedAtMs" << Q << ":" << comp_val << "}";

  xapp::g_http_queue.push(xapp::HttpOutboxItem{
      xapp::g_cfg.control_actions_url,
      "[E2SM-RC] UE=" + std::to_string(ue_id) + " | " + action_type + " [" +
          request_status + "/" +
          (execution_result.empty() ? "PENDING" : execution_result) + "]",
      oss.str()});
}

bool send_rc_control_command(const ue_id_e2sm_t *ue_e2sm, int64_t drb_id,
                             int64_t qfi, int64_t override_min_prb = -1,
                             int64_t override_ded_prb = -1) {
  (void)drb_id;
  if (!g_active_node.valid || !g_active_node.supports_rc_style_1 ||
      g_active_node.id.type != ngran_gNB_DU) {
    std::cerr << "[E2SM-RC SKIP] Controle ignorado: O-DU (ngran_gNB_DU) nao "
                 "selecionado.\n";
    return false;
  }

  constexpr int RC_RAN_FUNCTION_ID = 3;
  int64_t min_prb =
      (override_min_prb >= 0) ? override_min_prb : ((qfi > 1) ? 60 : 0);
  int64_t ded_prb =
      (override_ded_prb >= 0) ? override_ded_prb : ((qfi > 1) ? 20 : 0);

  rc_ctrl_req_data_t *ctrl_req =
      build_rc_prb_quota_ctrl_req(ue_e2sm, min_prb, 100, ded_prb);

  fflush(stdout);
  int saved_stdout = dup(STDOUT_FILENO);
  int pipefd[2];
  bool has_pipe = (pipe(pipefd) == 0);
  if (has_pipe) {
    dup2(pipefd[1], STDOUT_FILENO);
    close(pipefd[1]);
  }
  sm_ans_xapp_t ans =
      control_sm_xapp_api(&g_active_node.id, RC_RAN_FUNCTION_ID, ctrl_req);
  fflush(stdout);
  std::string captured;
  if (has_pipe) {
    dup2(saved_stdout, STDOUT_FILENO);
    close(saved_stdout);
    char buf[512];
    ssize_t n;
    while ((n = read(pipefd[0], buf, sizeof(buf) - 1)) > 0) {
      buf[n] = '\0';
      captured += buf;
    }
    close(pipefd[0]);
    if (!captured.empty()) {
      std::cout << captured;
    }
  } else if (saved_stdout >= 0) {
    close(saved_stdout);
  }
  free_rc_ctrl_req_data(ctrl_req);
  free(ctrl_req);
  if (!ans.success || captured.find("CONTROL-FAILURE") != std::string::npos) {
    return false;
  }
  return true;
}
void evaluate_rc_closed_loop(uint64_t ue_id, const ue_id_e2sm_t *ue_e2sm,
                             double dl_kbps, double ul_kbps,
                             const std::string &correlation_id,
                             int64_t now_ms) {
  double cur_sla = 2000.0;
  uint32_t cur_trigger = 3;
  uint32_t cur_verify = 3;
  int64_t cur_cooldown = 15000;
  bool cur_enabled = true;
  uint64_t cur_target_ue = 0;
  std::string cur_policy_name = "FWA Default Downlink SLA Policy";
  int64_t cur_policy_ver = 0;
  {
    std::lock_guard<std::mutex> plock(xapp::g_policy_mtx);
    cur_sla = xapp::g_cfg.sla_min_dl_kbps;
    cur_trigger = xapp::g_cfg.rc_trigger_samples;
    cur_verify = xapp::g_cfg.rc_verify_samples;
    cur_cooldown = xapp::g_cfg.rc_cooldown_ms;
    cur_enabled = xapp::g_cfg.control_enabled;
    cur_target_ue = xapp::g_cfg.target_ue_id;
    cur_policy_name = xapp::g_cfg.active_policy_name;
    cur_policy_ver = xapp::g_cfg.last_enforced_updated_at;
  }
  constexpr int kMinPrbSteps[4] = {25, 45, 65, 85};
  constexpr int kDedPrbSteps[4] = {5, 10, 20, 30};
  std::lock_guard<std::mutex> lock(g_rc_mtx);
  UeControlContext &ctx = g_ue_ctrl_map[ue_id];
  const std::string Q(1, 34);
  if (ctx.pending_verify.has_value()) {
    if (dl_kbps <= 0.01 && ul_kbps <= 0.01) {
      return;
    }
    PendingVerification &pv = ctx.pending_verify.value();
    if (pv.samples_remaining > 1) {
      pv.samples_remaining--;
      return;
    }
    double delta_pct =
        (pv.before_dl_kbps > 0.01)
            ? ((dl_kbps - pv.before_dl_kbps) / pv.before_dl_kbps) * 100.0
            : 0.0;
    std::string efficacy = "UNCHANGED";
    if (pv.is_rollback) {
      efficacy = (dl_kbps >= pv.before_dl_kbps || dl_kbps >= cur_sla)
                     ? "REVERTED_VERIFIED"
                     : "REVERTED_LOW_DL";
    } else if (delta_pct > 5.0 || dl_kbps >= cur_sla) {
      efficacy = "IMPROVED";
    } else if (delta_pct < -5.0) {
      efficacy = "DEGRADED";
    }
    if (pv.is_rollback) {
      ctx.cooldown_until_ms =
          std::max(ctx.cooldown_until_ms, now_ms + (cur_cooldown * 2));
      ctx.consecutive_degraded = 0;
      ctx.consecutive_healthy = 0;
    }
    std::string final_state =
        pv.is_rollback
            ? "ROLLED_BACK"
            : ((efficacy == "DEGRADED") ? "ROLLED_BACK" : "EXECUTED");
    std::ostringstream before_ss, after_ss;
    before_ss << std::fixed << std::setprecision(2) << "{" << Q << "dl_kbps"
              << Q << ":" << pv.before_dl_kbps << "," << Q << "ul_kbps" << Q
              << ":" << pv.before_ul_kbps << "}";
    after_ss << std::fixed << std::setprecision(2) << "{" << Q << "dl_kbps" << Q
             << ":" << dl_kbps << "," << Q << "ul_kbps" << Q << ":" << ul_kbps
             << "," << Q << "delta_pct" << Q << ":" << delta_pct << "," << Q
             << "efficacy" << Q << ":" << Q << efficacy << Q << "}";
    std::cout << std::endl
              << "[E2SM-RC VERIFY" << (pv.is_rollback ? " ROLLBACK" : "")
              << "] UE=" << ue_id << " | Step=" << ctx.prb_step
              << " | Before=" << pv.before_dl_kbps << " kbps"
              << " -> After=" << dl_kbps << " kbps" << " | Eficacia=["
              << efficacy << "] | Estado=[" << final_state << "]" << std::endl;
    enqueue_control_action_audit(
        pv.action_id, pv.correlation_id, ue_id, pv.trigger_reason,
        pv.action_type, pv.payload_sent, pv.request_status, final_state,
        before_ss.str(), after_ss.str(), pv.created_at_ms, now_ms);
    if (efficacy == "DEGRADED" && !pv.is_rollback) {
      ctx.prb_step = 0;
      std::string rb_id = xapp::generate_uuid_v4();
      std::string rb_reason =
          "Rollback automatico: degradacao apos intervencao (" + pv.action_id +
          ")";
      std::string rb_payload = "{" + Q + "style" + Q + ":2," + Q + "min_prb" +
                               Q + ":25," + Q + "ded_prb" + Q + ":5," + Q +
                               "mode" + Q + ":" + Q + "ROLLBACK" + Q + "}";
      bool rb_ok = send_rc_control_command(ue_e2sm, 5, 1, kMinPrbSteps[0],
                                           kDedPrbSteps[0]);
      std::string rb_status = rb_ok ? "ACKED" : "REJECTED";
      std::ostringstream rb_pending_ss;
      rb_pending_ss << "{" << Q << "efficacy" << Q << ":" << Q
                    << "PENDING_VERIFY" << Q << "}";
      std::cout << "[E2SM-RC ROLLBACK] UE=" << ue_id
                << " | Revertendo cota -> MinPRB=25%, DedPRB=5% | Protocolo="
                << rb_status << std::endl;
      if (rb_ok) {
        enqueue_control_action_audit(rb_id, correlation_id, ue_id, rb_reason,
                                     "RC_STYLE2_PRB_QUOTA_ROLLBACK", rb_payload,
                                     rb_status, "OBSERVING", after_ss.str(),
                                     rb_pending_ss.str(), now_ms, std::nullopt);
        ctx.pending_verify = PendingVerification{rb_id,
                                                 correlation_id,
                                                 ue_id,
                                                 rb_reason,
                                                 "RC_STYLE2_PRB_QUOTA_ROLLBACK",
                                                 rb_payload,
                                                 rb_status,
                                                 dl_kbps,
                                                 ul_kbps,
                                                 now_ms,
                                                 cur_verify,
                                                 true};
        return;
      } else {
        enqueue_control_action_audit(rb_id, correlation_id, ue_id, rb_reason,
                                     "RC_STYLE2_PRB_QUOTA_ROLLBACK", rb_payload,
                                     rb_status, "FAILED", after_ss.str(), "",
                                     now_ms, now_ms);
      }
    }
    ctx.pending_verify.reset();
    return;
  }
  if (dl_kbps <= 0.01 && ul_kbps <= 0.01) {
    ctx.consecutive_degraded = 0;
    ctx.consecutive_healthy = 0;
    return;
  }
  if (!cur_enabled || (cur_target_ue != 0 && cur_target_ue != ue_id)) {
    ctx.consecutive_degraded = 0;
    ctx.consecutive_healthy = 0;
    return;
  }
  bool is_rollback_trigger = false;
  int next_step = ctx.prb_step;
  if (dl_kbps < cur_sla) {
    ctx.consecutive_degraded++;
    ctx.consecutive_healthy = 0;
    if (ctx.consecutive_degraded < cur_trigger) {
      return;
    }
    if (now_ms < ctx.cooldown_until_ms) {
      return;
    }
    if (ctx.prb_step >= 3) {
      ctx.consecutive_degraded = 0;
      return;
    }
    next_step = ctx.prb_step + 1;
  } else {
    ctx.consecutive_degraded = 0;
    if (ctx.prb_step > 0) {
      ctx.consecutive_healthy++;
      if (ctx.consecutive_healthy < cur_trigger ||
          now_ms < ctx.cooldown_until_ms) {
        return;
      }
      next_step = 0;
      is_rollback_trigger = true;
    } else {
      ctx.consecutive_healthy = 0;
      return;
    }
  }
  const int target_min_prb = kMinPrbSteps[next_step];
  const int target_ded_prb = kDedPrbSteps[next_step];
  ctx.consecutive_degraded = 0;
  ctx.consecutive_healthy = 0;
  ctx.cooldown_until_ms = now_ms + cur_cooldown;
  std::string action_id = xapp::generate_uuid_v4();
  std::ostringstream trig_ss;
  trig_ss << std::fixed << std::setprecision(2) << "[" << cur_policy_name
          << "] ";
  if (is_rollback_trigger) {
    trig_ss << cur_trigger << " amostras DL >= " << cur_sla
            << " kbps (liberando cota Step " << ctx.prb_step << "->0)";
  } else {
    trig_ss << cur_trigger << " amostras DL < " << cur_sla
            << " kbps (escalonando Step " << ctx.prb_step << "->" << next_step
            << ")";
  }
  std::string trigger_reason = trig_ss.str();
  std::string action_type = is_rollback_trigger ? "RC_STYLE2_PRB_QUOTA_ROLLBACK"
                                                : "RC_STYLE2_SLICE_PRB_QUOTA";
  std::string payload_sent =
      "{" + Q + "style" + Q + ":2," + Q + "step" + Q + ":" +
      std::to_string(next_step) + "," + Q + "min_prb" + Q + ":" +
      std::to_string(target_min_prb) + "," + Q + "ded_prb" + Q + ":" +
      std::to_string(target_ded_prb) + "," + Q + "a1_ver" + Q + ":" +
      std::to_string(cur_policy_ver) + "}";
  bool acked = send_rc_control_command(ue_e2sm, 5, is_rollback_trigger ? 1 : 10,
                                       target_min_prb, target_ded_prb);
  std::string req_status = acked ? "ACKED" : "REJECTED";
  std::cout << std::endl
            << "[E2SM-RC " << (is_rollback_trigger ? "ROLLBACK" : "TRIGGER")
            << "] UE=" << ue_id << " | DL=" << dl_kbps
            << " kbps | Enviando RIC_CONTROL_REQUEST (Style 2, Action 6, Step="
            << next_step << ", MinPRB=" << target_min_prb
            << "%, DedPRB=" << target_ded_prb
            << "%) -> Protocolo=" << req_status << std::endl;
  std::ostringstream before_ss, pending_after_ss;
  before_ss << std::fixed << std::setprecision(2) << "{" << Q << "dl_kbps" << Q
            << ":" << dl_kbps << "," << Q << "ul_kbps" << Q << ":" << ul_kbps
            << "}";
  pending_after_ss << "{" << Q << "efficacy" << Q << ":" << Q << "PENDING" << Q
                   << "}";
  if (acked) {
    ctx.prb_step = next_step;
    enqueue_control_action_audit(action_id, correlation_id, ue_id,
                                 trigger_reason, action_type, payload_sent,
                                 req_status, "OBSERVING", before_ss.str(),
                                 pending_after_ss.str(), now_ms, std::nullopt);
    ctx.pending_verify = PendingVerification{
        action_id,   correlation_id, ue_id,      trigger_reason,
        action_type, payload_sent,   req_status, dl_kbps,
        ul_kbps,     now_ms,         cur_verify, is_rollback_trigger};
  } else {
    std::ostringstream fail_after_ss;
    fail_after_ss << "{" << Q << "efficacy" << Q << ":" << Q << "NOT_APPLIED"
                  << Q << "}";
    enqueue_control_action_audit(action_id, correlation_id, ue_id,
                                 trigger_reason, action_type, payload_sent,
                                 req_status, "FAILED", before_ss.str(),
                                 fail_after_ss.str(), now_ms, now_ms);
  }
}
void parse_kpm_format_1(const kpm_ind_msg_format_1_t *msg_frm_1,
                        xapp::UeKpmSnapshot &snap) {
  for (size_t j = 0; j < msg_frm_1->meas_data_lst_len; j++) {
    const meas_data_lst_t &data_item = msg_frm_1->meas_data_lst[j];
    size_t record_idx = 0;
    for (size_t i = 0; i < msg_frm_1->meas_info_lst_len; i++) {
      const meas_info_format_1_lst_t &info_item = msg_frm_1->meas_info_lst[i];
      if (info_item.meas_type.type != meas_type_t::NAME_MEAS_TYPE) {
        record_idx += info_item.label_info_lst_len;
        continue;
      }
      std::string meas_name(
          reinterpret_cast<const char *>(info_item.meas_type.name.buf),
          info_item.meas_type.name.len);
      for (size_t z = 0; z < info_item.label_info_lst_len; z++) {
        if (record_idx >= data_item.meas_record_len)
          break;
        const meas_record_lst_t &rec = data_item.meas_record_lst[record_idx++];
        double val = (rec.value == REAL_MEAS_VALUE) ? rec.real_val
                     : (rec.value == INTEGER_MEAS_VALUE)
                         ? static_cast<double>(rec.int_val)
                         : 0.0;
        if (meas_name == "DRB.UEThpDl") {
          snap.throughput_dl_kbps = val;
        } else if (meas_name == "DRB.UEThpUl") {
          snap.throughput_ul_kbps = val;
        } else if (meas_name == "RRU.PrbTotDl") {
          snap.prb_dl_usage_pct = std::min(100.0, std::max(0.0, val));
        } else if (meas_name == "RRU.PrbUsedDl") {
          snap.prb_dl_used = val;
        } else if (meas_name == "DRB.RlcSduDelayDl") {
          snap.rlc_sdu_delay_dl_ms = val;
        } else if (meas_name == "RRU.PrbAvailDl") {
          snap.prb_dl_available = val;
        } else if (meas_name == "RRU.PrbTotUl" ||
                   meas_name == "RRU.PrbUsedUl") {
          snap.prb_ul_used = val;
        } else if (meas_name == "RRU.PrbAvailUl") {
          snap.prb_ul_available = val;
        } else if (meas_name == "L1M.UL-SINR" || meas_name == "SINR") {
          snap.sinr_db = val;
        } else if (meas_name == "CQI" || meas_name == "DRB.CQI") {
          snap.cqi = val;
        } else if (meas_name == "BLER" || meas_name == "DRB.BlerDl") {
          snap.bler_dl = val;
        } else if (meas_name == "DRB.RlcPacketDropRateDl") {
          snap.rlc_packet_drop_rate_dl = val;
        } else if (meas_name == "DRB.PacketSuccessRateUlgNBUu") {
          snap.packet_success_rate_ul = val;
        }
      }
    }
  }
}
void process_ue_sample(xapp::UeKpmSnapshot &snap, const ue_id_e2sm_t *ue_e2sm,
                       int64_t arrival_ms, int64_t latency_us) {
  if (!snap.throughput_dl_kbps.has_value() &&
      !snap.throughput_ul_kbps.has_value()) {
    return;
  }
  uint64_t seq = xapp::g_event_seq.fetch_add(1, std::memory_order_relaxed);
  snap.source_node_id = xapp::g_cfg.source_node_id;
  snap.measurement_timestamp_ms = arrival_ms;
  snap.e2_latency_us = latency_us;
  {
    std::lock_guard<std::mutex> plock(xapp::g_policy_mtx);
    snap.sla_threshold_dl_kbps = xapp::g_cfg.sla_min_dl_kbps;
  }
  snap.event_id = snap.source_node_id + "-ue" + std::to_string(snap.ue_id) +
                  "-" + std::to_string(arrival_ms) + "-" + std::to_string(seq);
  xapp::compute_derived_and_diagnosis(snap);
  xapp::g_http_queue.push(xapp::HttpOutboxItem{
      xapp::g_cfg.telemetry_url, "[xApp-KPM] UE=" + std::to_string(snap.ue_id),
      xapp::serialize_snapshot_v1(snap)});
  if (snap.throughput_dl_kbps.has_value()) {
    evaluate_rc_closed_loop(snap.ue_id, ue_e2sm, *snap.throughput_dl_kbps,
                            snap.throughput_ul_kbps.value_or(0.0),
                            snap.event_id, snap.measurement_timestamp_ms);
  }
  if (ue_e2sm != nullptr && xapp::g_cfg.simulate_extra_ues > 0) {
    for (uint32_t idx = 1; idx <= xapp::g_cfg.simulate_extra_ues; ++idx) {
      xapp::UeKpmSnapshot extra = snap;
      extra.ue_id = snap.ue_id + idx;
      extra.event_id = xapp::generate_uuid_v4();
      if (extra.throughput_dl_kbps.has_value()) {
        double factor = (idx % 2 == 1) ? 1.28 : 0.86;
        extra.throughput_dl_kbps = (*extra.throughput_dl_kbps) * factor;
      }
      if (extra.throughput_ul_kbps.has_value()) {
        extra.throughput_ul_kbps =
            (*extra.throughput_ul_kbps) * (idx % 2 == 1 ? 1.15 : 0.90);
      }
      if (extra.prb_dl_used.has_value()) {
        extra.prb_dl_used = (*extra.prb_dl_used) * (idx % 2 == 1 ? 0.75 : 1.15);
      }
      xapp::compute_derived_and_diagnosis(extra);
      std::string extra_json = xapp::serialize_snapshot_v1(extra);
      std::ostringstream extra_lbl;
      extra_lbl << std::fixed << std::setprecision(2)
                << "[E2SM-KPM] UE=" << extra.ue_id
                << " | DL=" << extra.throughput_dl_kbps.value_or(0.0)
                << " kbps | " << extra.diagnosis;
      xapp::g_http_queue.push(xapp::HttpOutboxItem{
          xapp::g_cfg.telemetry_url, extra_lbl.str(), std::move(extra_json)});
      if (extra.throughput_dl_kbps.has_value()) {
        evaluate_rc_closed_loop(extra.ue_id, ue_e2sm, *extra.throughput_dl_kbps,
                                extra.throughput_ul_kbps.value_or(0.0),
                                extra.event_id, extra.measurement_timestamp_ms);
      }
    }
  }
}
void sm_cb_kpm(sm_ag_if_rd_t const *rd) {
  if (!rd || rd->type != INDICATION_MSG_AGENT_IF_ANS_V0 ||
      rd->ind.type != KPM_STATS_V3_0) {
    return;
  }
  auto now_tp = std::chrono::system_clock::now();
  int64_t arrival_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                           now_tp.time_since_epoch())
                           .count();
  int64_t now_us = time_now_us();
  const kpm_ind_data_t *ind = &rd->ind.kpm.ind;
  int64_t raw_start =
      static_cast<int64_t>(ind->hdr.kpm_ric_ind_hdr_format_1.collectStartTime);
  bool valid_start = (raw_start > 1600000000LL);
  int64_t origin_ms = valid_start ? (raw_start * 1000LL) : arrival_ms;
  int64_t latency_us = 0;
  if (valid_start && now_us >= 0) {
    int64_t collect_start_us = raw_start * 1000000LL;
    if (now_us >= collect_start_us &&
        (now_us - collect_start_us) < 60000000LL) {
      latency_us = now_us - collect_start_us;
    }
  }
  if (ind->msg.type == FORMAT_1_INDICATION_MESSAGE) {
    xapp::UeKpmSnapshot cell_snap{};
    parse_kpm_format_1(&ind->msg.frm_1, cell_snap);
    if (cell_snap.prb_dl_used.has_value()) {
      xapp::g_cell_prb_dl_used.store(cell_snap.prb_dl_used.value(),
                                     std::memory_order_relaxed);
    }
    if (cell_snap.prb_dl_available.has_value()) {
      xapp::g_cell_prb_dl_avail.store(cell_snap.prb_dl_available.value(),
                                      std::memory_order_relaxed);
    }
    if (cell_snap.prb_dl_usage_pct.has_value()) {
      xapp::g_cell_prb_dl_pct.store(cell_snap.prb_dl_usage_pct.value(),
                                    std::memory_order_relaxed);
    }
    if (cell_snap.throughput_dl_kbps.has_value() ||
        cell_snap.throughput_ul_kbps.has_value()) {
      process_ue_sample(cell_snap, nullptr, origin_ms, latency_us);
    }
  } else if (ind->msg.type == FORMAT_3_INDICATION_MESSAGE) {
    const kpm_ind_msg_format_3_t *msg = &ind->msg.frm_3;
    for (size_t i = 0; i < msg->ue_meas_report_lst_len; i++) {
      xapp::UeKpmSnapshot snap{};
      const ue_id_e2sm_t &ue = msg->meas_report_per_ue[i].ue_meas_report_lst;
      if (ue.type == GNB_UE_ID_E2SM) {
        snap.ue_id = ue.gnb.amf_ue_ngap_id;
      }
      parse_kpm_format_1(&msg->meas_report_per_ue[i].ind_msg_format_1, snap);
      const double dl = snap.throughput_dl_kbps.value_or(0.0);
      const double ul_kbps = snap.throughput_ul_kbps.value_or(0.0);
      std::cout << "[E2SM-KPM-UE] UE=" << snap.ue_id << " | DL=" << dl
                << " kbps | UL=" << ul_kbps << " kbps\n";
      process_ue_sample(snap, &ue, origin_ms, latency_us);
    }
  }
}
kpm_act_def_format_1_t
fill_act_def_frm_1(const ric_report_style_item_t *report_item) {
  kpm_act_def_format_1_t ad_frm_1{};
  size_t sz = report_item->meas_info_for_action_lst_len;
  ad_frm_1.meas_info_lst_len = sz;
  ad_frm_1.meas_info_lst = static_cast<meas_info_format_1_lst_t *>(
      calloc(sz, sizeof(meas_info_format_1_lst_t)));
  for (size_t i = 0; i < sz; i++) {
    auto *item = &ad_frm_1.meas_info_lst[i];
    item->meas_type.type = meas_type_t::NAME_MEAS_TYPE;
    item->meas_type.name =
        copy_byte_array(report_item->meas_info_for_action_lst[i].name);
    item->label_info_lst_len = 1;
    item->label_info_lst =
        static_cast<label_info_lst_t *>(calloc(1, sizeof(label_info_lst_t)));
    item->label_info_lst[0].noLabel =
        static_cast<enum_value_e *>(calloc(1, sizeof(enum_value_e)));
    *item->label_info_lst[0].noLabel = TRUE_ENUM_VALUE;
  }
  ad_frm_1.gran_period_ms = xapp::g_cfg.report_period_ms;
  return ad_frm_1;
}
void fill_sst_matching_cond(kpm_act_def_format_4_t &frm) {
  frm.matching_cond_lst_len = 1;
  frm.matching_cond_lst = static_cast<matching_condition_format_4_lst_t *>(
      calloc(1, sizeof(matching_condition_format_4_lst_t)));
  auto &test_info = frm.matching_cond_lst[0].test_info_lst;
  test_info.test_cond_type = S_NSSAI_TEST_COND_TYPE;
  test_info.S_NSSAI = TRUE_TEST_COND_TYPE;
  test_info.test_cond =
      static_cast<test_cond_e *>(calloc(1, sizeof(test_cond_e)));
  *test_info.test_cond = EQUAL_TEST_COND;
  test_info.test_cond_value =
      static_cast<test_cond_value_t *>(calloc(1, sizeof(test_cond_value_t)));
  test_info.test_cond_value->type = OCTET_STRING_TEST_COND_VALUE;
  test_info.test_cond_value->octet_string_value =
      static_cast<byte_array_t *>(calloc(1, sizeof(byte_array_t)));
  test_info.test_cond_value->octet_string_value->len = 1;
  test_info.test_cond_value->octet_string_value->buf =
      static_cast<uint8_t *>(calloc(1, sizeof(uint8_t)));
  test_info.test_cond_value->octet_string_value->buf[0] = 1;
}
kpm_sub_data_t
build_kpm_subscription(const ric_report_style_item_t *report_item) {
  kpm_sub_data_t kpm_sub{};
  kpm_sub.ev_trg_def.type = FORMAT_1_RIC_EVENT_TRIGGER;
  kpm_sub.ev_trg_def.kpm_ric_event_trigger_format_1.report_period_ms =
      xapp::g_cfg.report_period_ms;
  kpm_sub.sz_ad = 1;
  kpm_sub.ad = static_cast<kpm_act_def_t *>(calloc(1, sizeof(kpm_act_def_t)));
  if (report_item->report_style_type == STYLE_1_RIC_SERVICE_REPORT) {
    kpm_sub.ad->type = FORMAT_1_ACTION_DEFINITION;
    kpm_sub.ad->frm_1 = fill_act_def_frm_1(report_item);
  } else if (report_item->report_style_type == STYLE_4_RIC_SERVICE_REPORT) {
    kpm_sub.ad->type = FORMAT_4_ACTION_DEFINITION;
    fill_sst_matching_cond(kpm_sub.ad->frm_4);
    kpm_sub.ad->frm_4.action_def_format_1 = fill_act_def_frm_1(report_item);
  }
  return kpm_sub;
}
} // namespace
namespace xapp {
bool discover_and_subscribe_e2() {
  e2_node_arr_xapp_t nodes = e2_nodes_xapp_api();
  std::unique_ptr<e2_node_arr_xapp_t, decltype(&free_e2_node_arr_xapp)>
      nodes_guard(&nodes, free_e2_node_arr_xapp);
  if (nodes.len == 0) {
    std::cerr << "[Erro] Nenhum no E2 conectado ao Near-RT RIC.\n";
    return false;
  }
  std::cout << "=== xApp Closed-Loop KPM + E2SM-RC v5.0.1 (5G SA Real + C++17) "
               "Iniciado ===\n";
  std::cout << "SLA DL: " << g_cfg.sla_min_dl_kbps
            << " kbps | Trigger: " << g_cfg.rc_trigger_samples
            << " amostras | Cooldown: " << g_cfg.rc_cooldown_ms << " ms\n";
  constexpr int KPM_RAN_FUNCTION_ID = 2;
  constexpr int RC_RAN_FUNCTION_ID = 3;
  for (size_t i = 0; i < nodes.len; ++i) {
    e2_node_connected_xapp_t *n = &nodes.n[i];
    const bool is_du = (n->id.type == ngran_gNB_DU);
    if (!g_active_node.valid && is_du) {
      g_active_node.valid = true;
      g_active_node.id = cp_global_e2_node_id(&n->id);
    }
    std::string subscribed_styles;
    bool kpm_present = false;
    const int ran_type = static_cast<int>(n->id.type);
    for (size_t idx = 0; idx < n->len_rf; ++idx) {
      if (n->rf[idx].id == RC_RAN_FUNCTION_ID && is_du) {
        const auto &rc_def = n->rf[idx].defn.rc;
        if (rc_def.ctrl != nullptr && rc_def.ctrl->sz_seq_ctrl_style > 0) {
          for (size_t s = 0; s < rc_def.ctrl->sz_seq_ctrl_style; ++s) {
            if (rc_def.ctrl->seq_ctrl_style[s].style_type == 2) {
              g_active_node.valid = true;
              g_active_node.id = cp_global_e2_node_id(&n->id);
              g_active_node.supports_rc_style_1 = true;
              std::cout << "[E2-DISC-RC] O-DU (ngran_gNB_DU) E2SM-RC Style 2 "
                           "(PRB Quota) selecionado com sucesso!\n";
            }
          }
        }
      }
      if (n->rf[idx].id != KPM_RAN_FUNCTION_ID)
        continue;
      kpm_present = true;
      const auto &kpm_def = n->rf[idx].defn.kpm;
      if (kpm_def.sz_ric_report_style_list == 0) {
        std::cout << "[E2-METRICS] i=" << i << " ran_type=" << ran_type
                  << " style_list=0\n";
      }
      for (size_t j = 0; j < kpm_def.sz_ric_report_style_list; ++j) {
        const auto *report_item = &kpm_def.ric_report_style_list[j];
        auto style = report_item->report_style_type;
        bool has_thp_metric = false;
        std::string announced;
        for (size_t m = 0; m < report_item->meas_info_for_action_lst_len; ++m) {
          std::string mname(
              reinterpret_cast<const char *>(
                  report_item->meas_info_for_action_lst[m].name.buf),
              report_item->meas_info_for_action_lst[m].name.len);
          if (!announced.empty()) {
            announced += ",";
          }
          announced += mname;
          if (mname == "DRB.UEThpDl" || mname == "DRB.UEThpUl") {
            has_thp_metric = true;
          }
        }
        std::cout << "[E2-METRICS] i=" << i << " ran_type=" << ran_type
                  << " style=" << (style + 1)
                  << " metrics=" << (announced.empty() ? "none" : announced)
                  << "\n";
        if (style != STYLE_1_RIC_SERVICE_REPORT &&
            style != STYLE_4_RIC_SERVICE_REPORT) {
          continue;
        }
        if (!has_thp_metric) {
          continue;
        }
        kpm_sub_data_t kpm_sub = build_kpm_subscription(report_item);
        sm_ans_xapp_t ans = report_sm_xapp_api(&n->id, KPM_RAN_FUNCTION_ID,
                                               &kpm_sub, sm_cb_kpm);
        if (ans.success) {
          if (!subscribed_styles.empty()) {
            subscribed_styles += ",";
          }
          subscribed_styles += std::to_string(style + 1);
          std::cout << "[E2-SUB] Assinatura E2SM-KPM ativa (Report Style "
                    << (style + 1) << ")\n";
        }
        free_kpm_sub_data(&kpm_sub);
      }
    }
    if (!kpm_present) {
      std::cout << "[E2-METRICS] i=" << i << " ran_type=" << ran_type
                << " metrics=none\n";
    }
    std::cout << "[E2-NODE] i=" << i << " ran_type=" << static_cast<int>(n->id.type)
              << " styles="
              << (subscribed_styles.empty() ? "none" : subscribed_styles)
              << "\n";
  }
  return true;
}
} // namespace xapp