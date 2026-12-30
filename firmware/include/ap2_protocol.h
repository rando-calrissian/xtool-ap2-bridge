// SPDX-License-Identifier: GPL-3.0-or-later
// xTool SafetyPro AP2 wire protocol. Plain C++ with no Arduino code, so it can
// be tested on a PC (see test/test_protocol.cpp).
//
//   F0  45 73 60 01 00  <command> 0A  <checksum>  F7
//
// checksum = sum of every byte between F0 and the checksum, & 0x7F
#pragma once
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace ap2 {

const uint8_t PREFIX[5] = {0x45, 0x73, 0x60, 0x01, 0x00};
const int AUTO = -1;  // "level" value for Auto mode

inline std::string encode(const std::string &command) {
  std::string body(reinterpret_cast<const char *>(PREFIX), sizeof(PREFIX));
  body += command + "\n";
  unsigned sum = 0;
  for (unsigned char c : body) sum += c;
  return "\xF0" + body + static_cast<char>(sum & 0x7F) + "\xF7";
}

// level 0 is off, 1-4 are the fan levels, AUTO is Auto mode.
inline std::string levelCommand(int level) {
  return level == AUTO ? "M9039 C-1" : "M9039 A" + std::to_string(level);
}

// Joins Bluetooth notifications into frames and checks them.
class FrameReader {
 public:
  // Returns the text of each complete, valid frame.
  std::vector<std::string> feed(const uint8_t *data, size_t len) {
    std::vector<std::string> out;
    for (size_t i = 0; i < len; i++) {
      if (data[i] == 0xF0) {
        buf_.assign(1, '\xF0');
      } else if (!buf_.empty()) {
        buf_ += static_cast<char>(data[i]);
        if (data[i] == 0xF7) {
          std::string text;
          if (decode(text)) out.push_back(text);
          buf_.clear();
        } else if (buf_.size() > 512) {
          buf_.clear();
        }
      }
    }
    return out;
  }
  void reset() { buf_.clear(); }

 private:
  bool decode(std::string &text) const {
    if (buf_.size() < 9) return false;
    unsigned sum = 0;
    for (size_t i = 1; i < buf_.size() - 2; i++) sum += static_cast<unsigned char>(buf_[i]);
    if ((sum & 0x7F) != static_cast<unsigned char>(buf_[buf_.size() - 2])) return false;
    text = buf_.substr(6, buf_.size() - 8);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    return true;
  }
  std::string buf_;
};

struct Status {
  bool isAuto = false;
  int level = 0;   // manual: 0 off, 1-4. auto: the level it is running at
  int fault = 0;   // 1 filter door, 2 filter tag, 4 airflow (from xTool's error pages)
  int filter[5] = {0, 0, 0, 0, 0};  // pre, medium, carbon, dense carbon, HEPA (%)
  std::string firmware, serial;     // only sent in answer to M9033
};

// Reads an M9033 or M9039 reply. Returns false for anything else.
inline bool parseStatus(const std::string &text, Status &s) {
  std::vector<std::string> words;
  size_t pos = 0;
  while (pos < text.size()) {
    size_t end = text.find(' ', pos);
    if (end == std::string::npos) end = text.size();
    if (end > pos) words.push_back(text.substr(pos, end - pos));
    pos = end + 1;
  }
  if (words.empty() || (words[0] != "M9033" && words[0] != "M9039")) return false;
  bool gotMode = false;
  for (size_t i = 1; i < words.size(); i++) {
    const std::string &w = words[i];
    int n = atoi(w.c_str() + 1);
    switch (w[0]) {
      case 'V': s.firmware = w; break;
      case 'A': s.isAuto = false; s.level = n; gotMode = true; break;
      case 'C': s.isAuto = true; s.level = n < 0 ? 0 : n; gotMode = true; break;
      case 'S': s.fault = n; break;
      case 'E':
        s.serial.clear();
        for (char c : w.substr(1))
          if (isalnum(static_cast<unsigned char>(c))) s.serial += c;
        break;
      default:
        if (w[0] >= 'H' && w[0] <= 'L') s.filter[w[0] - 'H'] = n;
    }
  }
  return gotMode;
}

inline bool matches(const Status &s, int wanted) {
  return wanted == AUTO ? s.isAuto : (!s.isAuto && s.level == wanted);
}

}  // namespace ap2
