// g++ -std=c++17 -Iinclude test/test_protocol.cpp -o /tmp/t && /tmp/t
// The frames are ones sent to and received from a real AP2;
// the serial number has been replaced and that frame's checksum recalculated.
#include "ap2_protocol.h"
#include <cstdio>
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static std::string hex(const char *h) {
  std::string out; unsigned v; int n;
  while (sscanf(h, "%x%n", &v, &n) == 1) { out += (char)v; h += n; }
  return out;
}
static std::vector<std::string> feed(ap2::FrameReader &r, const std::string &s) {
  return r.feed((const uint8_t *)s.data(), s.size());
}

int main() {
  CHECK(ap2::encode("M9033") == hex("f0 45 73 60 01 00 4d 39 30 33 33 0a 3f f7"));
  CHECK(ap2::encode(ap2::levelCommand(0)) == hex("f0 45 73 60 01 00 4d 39 30 33 39 20 41 30 0a 56 f7"));
  CHECK(ap2::encode(ap2::levelCommand(4)) == hex("f0 45 73 60 01 00 4d 39 30 33 39 20 41 34 0a 5a f7"));
  CHECK(ap2::levelCommand(ap2::AUTO) == "M9039 C-1");

  std::string a1 = hex("f0 45 73 60 01 00 4d 39 30 33 39 20 41 31 20 44 30 20 48 30 20 49 30 20 4a 30 20 4b 30 20 4c 30 20 53 30 0a 10 f7");
  ap2::FrameReader r; ap2::Status s;
  auto got = feed(r, a1);
  CHECK(got.size() == 1 && ap2::parseStatus(got[0], s));
  CHECK(!s.isAuto && s.level == 1 && s.fault == 0 && ap2::matches(s, 1) && !ap2::matches(s, 0));

  std::string split = a1.substr(0, 20), rest = a1.substr(20);
  CHECK(feed(r, split).empty() && feed(r, rest).size() == 1);   // 20-byte notifications
  CHECK(feed(r, a1 + a1).size() == 2);
  std::string broken = a1; broken[13] = '4';
  CHECK(feed(r, broken).empty());                               // bad checksum
  CHECK(feed(r, a1.substr(0, 9) + a1).size() == 1);             // recovers after a cut frame

  auto full = feed(r, ap2::encode("M9033 V40.212.007.4528.01 B03 C0 D1 H77 I89 J97 K93 L92 S4 E:\"TEST0001\""));
  CHECK(full.size() == 1 && ap2::parseStatus(full[0], s));
  CHECK(s.isAuto && s.level == 0 && s.fault == 4 && ap2::matches(s, ap2::AUTO) && !ap2::matches(s, 0));
  CHECK(s.filter[0] == 77 && s.filter[4] == 92 && s.serial == "TEST0001" && s.firmware == "V40.212.007.4528.01");
  CHECK(!ap2::parseStatus("M9099 A1", s));
  puts("all protocol tests passed");
}
