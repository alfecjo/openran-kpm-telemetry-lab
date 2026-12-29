#pragma once

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <string>

namespace xapp {

inline std::string get_env_str(const char *key, const std::string &fallback) {
  const char *val = std::getenv(key);
  return (val && *val) ? std::string(val) : fallback;
}

inline double get_env_double(const char *key, double fallback) {
  const char *val = std::getenv(key);
  if (!val || !*val)
    return fallback;
  try {
    return std::stod(val);
  } catch (...) {
    return fallback;
  }
}

inline uint64_t get_env_uint64(const char *key, uint64_t fallback) {
  const char *val = std::getenv(key);
  if (!val || !*val)
    return fallback;
  try {
    return std::stoull(val);
  } catch (...) {
    return fallback;
  }
}

struct XappConfig {
  std::string telemetry_url =
      get_env_str("XAPP_BACKEND_URL", "http://localhost:8080/api/v1/telemetry");
  std::string control_actions_url =
      get_env_str("XAPP_CONTROL_ACTIONS_URL",
                  "http://localhost:8080/api/v1/control-actions");
  std::string source_node_id =
      get_env_str("XAPP_SOURCE_NODE_ID", "flexric-e2-node");
  uint32_t report_period_ms =
      static_cast<uint32_t>(get_env_uint64("XAPP_REPORT_PERIOD_MS", 1000));
  double sla_min_dl_kbps = get_env_double("XAPP_SLA_MIN_DL_KBPS", 2000.00);
  size_t queue_max_size =
      static_cast<size_t>(get_env_uint64("XAPP_QUEUE_MAX_SIZE", 1000));

  uint32_t rc_trigger_samples =
      static_cast<uint32_t>(get_env_uint64("XAPP_RC_TRIGGER_SAMPLES", 3));
  uint32_t rc_verify_samples =
      static_cast<uint32_t>(get_env_uint64("XAPP_RC_VERIFY_SAMPLES", 3));
  std::string a1_policy_url = get_env_str(
      "XAPP_A1_POLICY_URL", "http://localhost:8080/api/v1/a1/policies/active");
  int64_t rc_cooldown_ms =
      static_cast<int64_t>(get_env_uint64("XAPP_RC_COOLDOWN_MS", 15000));
  bool control_enabled = true;
  uint64_t target_ue_id = 0;
  uint32_t simulate_extra_ues =
      static_cast<uint32_t>(get_env_uint64("XAPP_SIMULATE_EXTRA_UES", 2));
  std::string active_policy_name = "FWA Default Downlink SLA Policy";
  int64_t last_enforced_updated_at = 0;
};

inline XappConfig g_cfg;
inline std::mutex g_policy_mtx;
inline std::atomic<bool> g_a1_stop{false};
inline std::atomic<uint64_t> g_event_seq{0};

} // namespace xapp
