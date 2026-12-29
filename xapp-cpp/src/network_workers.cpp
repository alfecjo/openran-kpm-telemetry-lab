#include "network_workers.hpp"

#include "app_config.hpp"
#include "http_outbox.hpp"
#include "json_utils.hpp"

#include <chrono>
#include <curl/curl.h>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

namespace xapp {

void a1_policy_sync_worker() {
  CURL *curl = curl_easy_init();
  if (!curl)
    return;

  curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 600L);
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 300L);

  while (!g_a1_stop.load(std::memory_order_relaxed)) {
    std::string response_body;
    curl_easy_setopt(curl, CURLOPT_URL, g_cfg.a1_policy_url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_to_string);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response_body);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

    if (res == CURLE_OK && http_code == 200 && !response_body.empty()) {
      auto sla_opt = extract_json_number(response_body, "slaMinDlKbps");
      auto trig_opt = extract_json_number(response_body, "triggerSamples");
      auto ver_opt = extract_json_number(response_body, "verifySamples");
      auto cd_opt = extract_json_number(response_body, "cooldownMs");
      auto en_opt = extract_json_bool(response_body, "controlEnabled");
      auto target_opt = extract_json_int64(response_body, "targetUeId");
      auto upd_opt = extract_json_number(response_body, "updatedAtMs");
      auto status_opt = extract_json_string(response_body, "enforcementStatus");
      auto name_opt = extract_json_string(response_body, "policyName");

      if (sla_opt && trig_opt && ver_opt && cd_opt && en_opt) {
        int64_t updated_at = upd_opt ? static_cast<int64_t>(*upd_opt) : 0;
        bool need_ack = false;

        {
          std::lock_guard<std::mutex> lock(g_policy_mtx);
          g_cfg.sla_min_dl_kbps = *sla_opt;
          g_cfg.rc_trigger_samples = static_cast<uint32_t>(*trig_opt);
          g_cfg.rc_verify_samples = static_cast<uint32_t>(*ver_opt);
          g_cfg.rc_cooldown_ms = static_cast<int64_t>(*cd_opt);
          g_cfg.control_enabled = *en_opt;
          g_cfg.target_ue_id = (target_opt && *target_opt > 0)
                                   ? static_cast<uint64_t>(*target_opt)
                                   : 0;
          if (name_opt)
            g_cfg.active_policy_name = *name_opt;

          if (updated_at != g_cfg.last_enforced_updated_at ||
              (status_opt && *status_opt != "ENFORCED")) {
            g_cfg.last_enforced_updated_at = updated_at;
            need_ack = true;
          }
        }

        if (need_ack) {
          const std::string Q(1, 34);
          std::string ack_url = g_cfg.a1_policy_url + "/ack";
          std::string ack_payload = "{" + Q + "updatedAtMs" + Q + ":" +
                                    std::to_string(updated_at) + "}";

          struct curl_slist *headers =
              curl_slist_append(nullptr, "Content-Type: application/json");
          curl_easy_setopt(curl, CURLOPT_URL, ack_url.c_str());
          curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
          curl_easy_setopt(curl, CURLOPT_POSTFIELDS, ack_payload.c_str());
          curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE,
                           static_cast<long>(ack_payload.size()));
          std::string discard;
          curl_easy_setopt(curl, CURLOPT_WRITEDATA, &discard);

          if (curl_easy_perform(curl) == CURLE_OK) {
            std::cout << std::endl
                      << "[A1-POLICY ENFORCED] Politica ativa: "
                      << g_cfg.active_policy_name
                      << " | SLA=" << g_cfg.sla_min_dl_kbps << " kbps"
                      << " | Trigger=" << g_cfg.rc_trigger_samples
                      << " | Cooldown=" << g_cfg.rc_cooldown_ms << " ms"
                      << " | Controle="
                      << (g_cfg.control_enabled ? "ATIVO" : "OBSERVACAO")
                      << std::endl;
          }
          curl_slist_free_all(headers);
          curl_easy_setopt(curl, CURLOPT_HTTPHEADER, nullptr);
        }
      }
    }

    for (int s = 0; s < 20 && !g_a1_stop.load(std::memory_order_relaxed); ++s) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  }

  curl_easy_cleanup(curl);
}

void http_outbox_worker() {
  CURL *curl = curl_easy_init();
  struct curl_slist *headers = nullptr;

  if (curl) {
    headers = curl_slist_append(headers, "Content-Type: application/json");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 500L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 250L);
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
  }

  HttpOutboxItem item;
  while (g_http_queue.pop(item)) {
    if (!curl)
      continue;

    curl_easy_setopt(curl, CURLOPT_URL, item.url.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, item.json_payload.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE,
                     static_cast<long>(item.json_payload.size()));

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
      std::cerr << item.tag << " -> [HTTP] Offline (" << curl_easy_strerror(res)
                << ") | Dropped=" << g_http_queue.dropped_count() << "\n";
    } else {
      long http_code = 0;
      curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
      if (item.tag.find("[E2SM-RC]") != std::string::npos || http_code >= 400) {
        std::cout << item.tag << " -> [HTTP] " << http_code << "\n";
      }
    }
  }

  if (headers)
    curl_slist_free_all(headers);
  if (curl)
    curl_easy_cleanup(curl);
}

} // namespace xapp
