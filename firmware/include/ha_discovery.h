// SPDX-License-Identifier: GPL-3.0-or-later
// Home Assistant MQTT discovery messages. Plain C++ so it can be tested on a PC.
#pragma once
#include <string>
#include <vector>

namespace ha {

struct Message {
  std::string topic, payload;
};

// base: MQTT topic prefix, e.g. "ap2". id: unique per board.
inline std::vector<Message> discovery(const std::string &base, const std::string &id) {
  auto q = [](const std::string &s) { return "\"" + s + "\""; };
  const std::string state = q(base + "/state"), set = q(base + "/set");
  const std::string bridge = "{\"topic\":" + q(base + "/bridge") + "}";
  const std::string link = "{\"topic\":" + state +
      ",\"value_template\":\"{{ 'online' if value_json.connected else 'offline' }}\"}";
  const std::string device = ",\"device\":{\"identifiers\":[" + q(id) +
      "],\"name\":\"AP2 purifier\",\"manufacturer\":\"xTool\",\"model\":\"SafetyPro AP2\"}}";

  std::vector<Message> out;
  out.push_back({"homeassistant/fan/" + id + "/config",
      "{\"name\":null,\"unique_id\":" + q(id + "_fan") +
      ",\"state_topic\":" + state +
      ",\"state_value_template\":\"{{ 'ON' if value_json.level > 0 or value_json.mode == 'auto' else 'OFF' }}\""
      ",\"command_topic\":" + set + ",\"payload_on\":\"ON\",\"payload_off\":\"OFF\""
      ",\"percentage_state_topic\":" + state + ",\"percentage_value_template\":\"{{ value_json.level }}\""
      ",\"percentage_command_topic\":" + set + ",\"speed_range_min\":1,\"speed_range_max\":4"
      ",\"preset_modes\":[\"auto\"],\"preset_mode_state_topic\":" + state +
      ",\"preset_mode_value_template\":\"{{ 'auto' if value_json.mode == 'auto' else 'None' }}\""
      ",\"preset_mode_command_topic\":" + set +
      ",\"availability_mode\":\"all\",\"availability\":[" + bridge + "," + link + "]" + device});
  out.push_back({"homeassistant/binary_sensor/" + id + "_link/config",
      "{\"name\":\"Bluetooth\",\"unique_id\":" + q(id + "_link") +
      ",\"device_class\":\"connectivity\",\"entity_category\":\"diagnostic\",\"state_topic\":" + state +
      ",\"value_template\":\"{{ 'ON' if value_json.connected else 'OFF' }}\",\"availability\":[" + bridge + "]" + device});
  out.push_back({"homeassistant/binary_sensor/" + id + "_fault/config",
      "{\"name\":\"Fault\",\"unique_id\":" + q(id + "_fault") +
      ",\"device_class\":\"problem\",\"state_topic\":" + state +
      ",\"value_template\":\"{{ 'ON' if value_json.fault > 0 else 'OFF' }}\""
      ",\"json_attributes_topic\":" + state +
      ",\"json_attributes_template\":\"{{ {'code': value_json.fault, 'reason': value_json.fault_text} | tojson }}\""
      ",\"availability_mode\":\"all\",\"availability\":[" + bridge + "," + link + "]" + device});
  return out;
}

}  // namespace ha
