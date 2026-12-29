#include "json_utils.hpp"

#include <cctype>
#include <cmath>
#include <iomanip>
#include <random>
#include <sstream>

namespace xapp {

std::string generate_uuid_v4() {
  static thread_local std::mt19937_64 rng(std::random_device{}());
  std::uniform_int_distribution<uint64_t> dist;
  uint64_t part1 = dist(rng);
  uint64_t part2 = dist(rng);

  part1 = (part1 & 0xFFFFFFFFFFFF0FFFULL) | 0x0000000000004000ULL;
  part2 = (part2 & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;

  std::ostringstream oss;
  oss << std::hex << std::setfill('0') << std::setw(8) << (part1 >> 32) << "-"
      << std::setw(4) << ((part1 >> 16) & 0xFFFF) << "-" << std::setw(4)
      << (part1 & 0xFFFF) << "-" << std::setw(4) << (part2 >> 48) << "-"
      << std::setw(12) << (part2 & 0x0000FFFFFFFFFFFFULL);
  return oss.str();
}

std::string opt_to_json(const std::optional<double> &val) {
  if (!val.has_value() || std::isnan(val.value()) || std::isinf(val.value())) {
    return "null";
  }
  std::ostringstream oss;
  oss << std::fixed << std::setprecision(2) << val.value();
  return oss.str();
}

std::string escape_json(const std::string &s) {
  std::ostringstream oss;
  for (char c : s) {
    switch (c) {
    case '"':
      oss << "\\\"";
      break;
    case '\\':
      oss << "\\\\";
      break;
    case '\n':
      oss << "\\n";
      break;
    case '\r':
      oss << "\\r";
      break;
    default:
      oss << c;
      break;
    }
  }
  return oss.str();
}

size_t curl_write_to_string(void *contents, size_t size, size_t nmemb,
                            void *userp) {
  size_t total = size * nmemb;
  static_cast<std::string *>(userp)->append(static_cast<char *>(contents),
                                            total);
  return total;
}

std::optional<int64_t> extract_json_int64(const std::string &json,
                                          const std::string &key) {
  const std::string Q(1, 34);
  std::string pattern = Q + key + Q + ":";
  size_t pos = json.find(pattern);
  if (pos == std::string::npos)
    return std::nullopt;
  pos += pattern.size();
  while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t'))
    pos++;
  size_t end = pos;
  while (end < json.size() && (std::isdigit(json[end]) || json[end] == '-'))
    end++;
  if (end == pos)
    return std::nullopt;
  try {
    return std::stoll(json.substr(pos, end - pos));
  } catch (...) {
    return std::nullopt;
  }
}

std::optional<double> extract_json_number(const std::string &json,
                                          const std::string &key) {
  const std::string Q(1, 34);
  std::string pattern = Q + key + Q + ":";
  size_t pos = json.find(pattern);
  if (pos == std::string::npos)
    return std::nullopt;
  pos += pattern.size();
  while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t'))
    pos++;
  size_t end = pos;
  while (end < json.size() &&
         (std::isdigit(json[end]) || json[end] == '.' || json[end] == '-'))
    end++;
  if (end == pos)
    return std::nullopt;
  try {
    return std::stod(json.substr(pos, end - pos));
  } catch (...) {
    return std::nullopt;
  }
}

std::optional<bool> extract_json_bool(const std::string &json,
                                      const std::string &key) {
  const std::string Q(1, 34);
  std::string pattern = Q + key + Q + ":";
  size_t pos = json.find(pattern);
  if (pos == std::string::npos)
    return std::nullopt;
  pos += pattern.size();
  while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t'))
    pos++;
  if (json.compare(pos, 4, "true") == 0)
    return true;
  if (json.compare(pos, 5, "false") == 0)
    return false;
  return std::nullopt;
}

std::optional<std::string> extract_json_string(const std::string &json,
                                               const std::string &key) {
  const std::string Q(1, 34);
  std::string pattern = Q + key + Q + ":" + Q;
  size_t pos = json.find(pattern);
  if (pos == std::string::npos)
    return std::nullopt;
  pos += pattern.size();
  size_t end = json.find(Q, pos);
  if (end == std::string::npos)
    return std::nullopt;
  return json.substr(pos, end - pos);
}

} // namespace xapp
