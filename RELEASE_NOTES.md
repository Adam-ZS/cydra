# Cydra v0.3.1: glass and kick

Small release, two real changes.

## Mass deauth actually kicks

`DEAUTH FLOOD` used to send unicast frames only to clients it had sniffed on
its own channel. If it learned nothing, nothing happened, and what it learned
was thin because the radio spends 90 ms per channel.

It now keeps a registry of every access point it hears (beacon and probe
response frames, up to 40) and sends a broadcast deauth plus disassoc from each
AP every cycle, rotating through the list so no AP starves. Learned clients
still get the four-direction unicast burst. The screen shows the AP count next
to the channel, so you can see the list filling.

`BOOT` or any header tap stops it immediately.

## Glass controls

Menu rows and home tiles are drawn with a lit top edge, shaded bottom edge,
rim light, shadow and a specular dot instead of a flat rounded rectangle. It is
still all integer maths on TFT_eSPI primitives: no assets, no framebuffer, and
it follows whichever theme is active.

## Hang fix

Several screens waited for a touch release with an unbounded `while (pressed())`
loop. A single stuck or noisy sample could park the firmware there forever, and
that is why some tools felt like they would not stop. All 17 loops now go
through `waitRelease(400)`, which gives up after 400 ms no matter what the panel
reports.

## Flashing

| Board | File | Offset |
| --- | --- | --- |
| ESP32-2432S028R (2.8") | `cydra-cyd28-full.bin` | `0x0` |
| ESP32-3248S035 (3.5") | `cydra-cyd35-full.bin` | `0x0` |

```bash
esptool.py --chip esp32 --port /dev/ttyUSB0 write_flash 0x0 cydra-cyd28-full.bin
```
