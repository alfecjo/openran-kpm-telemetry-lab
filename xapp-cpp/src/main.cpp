#include "app_config.hpp"
#include "e2_ric_engine.hpp"
#include "http_outbox.hpp"
#include "network_workers.hpp"

#include <curl/curl.h>
#include <thread>
#include <unistd.h>

extern "C" {
#include "e42_xapp_api.h"
}

int main(int argc, char *argv[]) {
  curl_global_init(CURL_GLOBAL_ALL);
  xapp::g_http_queue.init(xapp::g_cfg.queue_max_size);

  std::thread worker_thread(xapp::http_outbox_worker);
  std::thread a1_thread(xapp::a1_policy_sync_worker);

  fr_args_t args = init_fr_args(argc, argv);
  init_xapp_api(&args);
  sleep(1);

  if (!xapp::discover_and_subscribe_e2()) {
    xapp::g_a1_stop.store(true, std::memory_order_relaxed);
    if (a1_thread.joinable()) {
      a1_thread.join();
    }
    xapp::g_http_queue.shutdown();
    if (worker_thread.joinable()) {
      worker_thread.join();
    }
    curl_global_cleanup();
    return 1;
  }

  xapp_wait_end_api();
  while (!try_stop_xapp_api()) {
    usleep(1000);
  }

  xapp::g_a1_stop.store(true, std::memory_order_relaxed);
  if (a1_thread.joinable()) {
    a1_thread.join();
  }
  xapp::g_http_queue.shutdown();
  if (worker_thread.joinable()) {
    worker_thread.join();
  }
  curl_global_cleanup();
  return 0;
}
