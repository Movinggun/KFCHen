/*
 * Copyright (C) 2026 KFCHen contributors.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace payload_detail {

struct payload_ini_options {
  bool autoload = false;
  bool after_shellui_broker = false;
};

inline char option_lower_ascii(char value) {
  return value >= 'A' && value <= 'Z' ? value - 'A' + 'a' : value;
}

inline bool option_equals(std::string_view left, std::string_view right) {
  if (left.size() != right.size())
    return false;
  for (std::size_t index = 0; index < left.size(); ++index)
    if (option_lower_ascii(left[index]) != option_lower_ascii(right[index]))
      return false;
  return true;
}

inline payload_ini_options parse_payload_ini_options(std::string_view query) {
  payload_ini_options result;
  std::size_t offset = 0;
  while (offset < query.size()) {
    const std::size_t separator = query.find_first_of("&;", offset);
    const std::string_view pair = query.substr(
        offset, separator == std::string_view::npos ? separator
                                                   : separator - offset);
    offset = separator == std::string_view::npos ? query.size()
                                                 : separator + 1;
    const std::size_t equals = pair.find('=');
    const std::string_view key = pair.substr(0, equals);
    const std::string_view value = equals == std::string_view::npos
                                       ? std::string_view{}
                                       : pair.substr(equals + 1);
    if (option_equals(key, "autoload")) {
      result.autoload = value.empty() || option_equals(value, "1") ||
                        option_equals(value, "true") ||
                        option_equals(value, "yes") ||
                        option_equals(value, "on") ||
                        option_equals(value, "enable") ||
                        option_equals(value, "enabled");
    } else if (option_equals(key, "after") &&
               option_equals(value, "shellui-broker")) {
      result.after_shellui_broker = true;
    }
  }
  return result;
}

inline std::string format_payload_ini_entry(
    std::string_view name, const payload_ini_options &options) {
  std::string line(name);
  if (options.autoload || options.after_shellui_broker) {
    line += '?';
    if (options.autoload)
      line += "autoload";
    if (options.after_shellui_broker) {
      if (options.autoload)
        line += '&';
      line += "after=shellui-broker";
    }
  }
  line += '\n';
  return line;
}

} // namespace payload_detail
