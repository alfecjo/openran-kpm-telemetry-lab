#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace xapp {

std::string generate_uuid_v4();
std::string opt_to_json(const std::optional<double> &val);
std::string escape_json(const std::string &s);
size_t curl_write_to_string(void *contents, size_t size, size_t nmemb,
                            void *userp);

std::optional<int64_t> extract_json_int64(const std::string &json,
                                          const std::string &key);
std::optional<double> extract_json_number(const std::string &json,
                                          const std::string &key);
std::optional<bool> extract_json_bool(const std::string &json,
                                      const std::string &key);
std::optional<std::string> extract_json_string(const std::string &json,
                                               const std::string &key);

} // namespace xapp
