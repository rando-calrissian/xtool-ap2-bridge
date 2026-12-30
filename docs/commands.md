# HTTP and MQTT commands

## Several machines

Each machine has its own request, and the AP2 runs at the highest level any of them
asks for. One machine finishing can't switch the fan off while another needs it.
Requests are named with `source`: 1-20 letters, digits, `-` or `_`.

Off on the web page is different: it drops every request and stops the fan.

## HTTP

| Address | Does |
|---|---|
| `/` | Page with buttons, and who wants what |
| `/status` | State as JSON, with the AP2's serial number |
| `/fan?level=2&source=laser` | `off`, `0`-`4`, `on` or `auto` |
| `/fan?level=3&source=laser&off_after=600` | Release it after 600 s |
| `/fan?level=3&source=laser&ttl=600` | Release it unless repeated within 600 s |
| `/off?source=laser&delay=300` | Release in 300 s (run-on). Without `delay`, now |
| `/off?all=1` | Drop every request and switch off now |
| `/forget` | Forget the saved AP2 and its bond |

Without `source`, a request belongs to `web`. Add `refresh=1` to repeat a request
without undoing a change made at the AP2's own buttons.

The answer is 200 when the AP2 is connected and 202 when the request has to wait for it.

Requests survive a lost connection to the AP2 and are sent again when it is back. If
that takes more than 10 minutes, only those that are still being repeated are kept.

## MQTT

| Topic | Use |
|---|---|
| `ap2/state` | Same JSON as `/status`, retained |
| `ap2/set` | Send `off`, `0`-`4`, `on` or `auto` |
| `ap2/off_delay` | Send seconds until release |
| `ap2/set/laser`, `ap2/off_delay/laser` | The same, for the source `laser` |
| `ap2/bridge` | `online` / `offline` |

Without a source these count as `home-assistant`.

Home Assistant gets a fan with four speeds and an `auto` preset, a Bluetooth connection
sensor and a fault sensor.
