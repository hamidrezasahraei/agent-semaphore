# agent-semaphore

A physical desk traffic light showing AI agent status, driven by Claude Code hooks. Neat, not useful — but fun.

```
🔴 RED    = an agent is working
🟡 YELLOW = an agent is waiting for your input/permission
🟢 GREEN  = all idle
```

![Hero image](docs/images/hero-red.jpg)

## What it is

A real HTTP-connected traffic light that watches your Claude Code session. When Claude Code is running a tool, the light turns red. When it's waiting for you to approve a permission or action, it turns yellow. When everything's done, it's green.

Multi-agent aware: if you run multiple agents (Claude Code sessions, or custom agents via curl), it aggregates across all of them—yellow if *any* agent waits, else red if *any* agent works, else green.

The light plugs into your LAN and listens for HTTP requests from Claude Code hooks. Each state change is instant (~100ms from hook fire to photon).

## Neat, not useful

You could do the same thing with desktop notifications, Slack messages, or phone pings—all free, all built into Claude Code's standard features, all instant. This light is deliberately the over-engineered fun version. It was built because the idea of a physical status indicator sitting on a desk felt cool, not because it's better than alternatives.

If you want the practical version: merge the hooks, turn off the curl calls, and pipe to your own notification system.

![Parts](docs/images/parts.jpg)
![Assembly](docs/images/assembly.jpg)

## Parts (~€40 total)

- **Arduino Nano ESP32** — the brains. Pick one with male headers pre-soldered (saves soldering).
- **WS2812B 8-LED addressable RGB stick** (~€5) — cheap on AliExpress/Banggood.
- **3 wires** — salvage from a scrap ribbon cable. Any three wires work; I used 26 AWG.
- **Soldering iron + solder** — to connect the three wires.
- **Housing** — Printables model [864750](https://www.printables.com/model/864750) by [Mofantastico](https://www.printables.com/social/324370-mofantastico/models). Free download, 3D-print friendly. Credit them—it's a genuinely nice design.

Total cost is the microcontroller + LED stick. Everything else you probably have lying around.

## Wiring

| Stick Pad | Nano Pin | Notes |
|-----------|----------|-------|
| GND | GND | ground |
| DIN | D2* | data signal |
| 5V | 3V3 | see below |

**Why 3.3V on a "5V" LED stick?**  
The spec says 4–7 VDC input, but 3.3V works fine at low brightness. More importantly: the Nano's GPIO pins output 3.3V. On a 5V stick, that's technically out-of-spec (logic high is ~2.4V min). By powering the stick at 3.3V, the 3.3V data signal becomes spec-compliant without a level shifter. Brightness caps at ~80/255, which is plenty for a desk light.

**Pin numbering trap:**  
The pad labeled "D2" on the Nano ESP32 is GPIO5 internally. The Adafruit NeoPixel library talks to the ESP32's RMT peripheral, which doesn't respect the silkscreen labels. On my board, with the data wire soldered to the D2 pad, the value that works is `D5` in code. If your LEDs stay dark after flashing, don't trust labels—run a [pin scanner sketch](https://github.com/espressif/arduino-esp32/blob/master/libraries/esp32/examples/GPIO/gpio_test/gpio_test.ino) to find the right one. (This is a known gotcha on the Nano ESP32; the Arduino team has acknowledged it.)

![Joints](docs/images/joints.jpg)

## Flashing

### Hardware setup
1. Solder three wires to the LED stick: 5V pad, GND, DIN.
2. Connect Nano 3V3 ↔ stick 5V, Nano GND ↔ stick GND, Nano D2 ↔ stick DIN.
3. Plug Nano into USB (your laptop).

### Arduino IDE
1. Install [Arduino IDE 2.x](https://www.arduino.cc/en/software).
2. Add the board: **Tools → Boards Manager** → search "esp32" → install "Arduino ESP32 Boards" (by Espressif).
3. Add the library: **Tools → Manage Libraries** → search "Adafruit NeoPixel" → install it.
4. Select the board: **Tools → Board → Arduino ESP32 Boards → Arduino Nano ESP32**.
5. Open `frimware/semaphore/semaphore.ino` (note: the `.ino` must live in a folder with the same name—Arduino IDE requires this).
6. Edit the `YOUR_WIFI_NAME` and `YOUR_WIFI_PASSWORD` constants at the top.
   - **2.4 GHz WiFi only.** The ESP32 has no 5 GHz radio. If you're on a 5 GHz-only network, it won't connect.
7. **Tools → Upload** (or Ctrl+U).
8. Watch the serial monitor (115200 baud) for `Connected, IP: x.x.x.x`.

### Boot animation
On successful boot, the light cycles red → yellow → green → idle. If it stays off or red, check the serial monitor for errors.

## Device API

The device listens on port 80 at `http://<ip>` or `http://semaphore.local` if mDNS works.

### `/set?agent=<name>&state=<state>`

Report an agent's state. The device aggregates across all known agents and sets the light:
- **any agent is WAITING** → yellow
- **else any agent is WORKING** → red  
- **else** → green
- **if an agent sends `gone`** → that agent is forgotten (doesn't count anymore)

States: `working` | `waiting` | `idle` | `gone`

```bash
# Claude Code agent is working
curl 'http://192.168.1.100/set?agent=claude&state=working'

# Another agent (e.g., a custom monitor) is waiting for approval
curl 'http://192.168.1.100/set?agent=monitor&state=waiting'

# Idle or done
curl 'http://192.168.1.100/set?agent=claude&state=idle'

# Forget this agent entirely
curl 'http://192.168.1.100/set?agent=claude&state=gone'
```

### `/color?c=<color>`

Manual override (useful for testing). Clears on the next `/set` call.

States: `red` | `yellow` | `green` | `off`

```bash
curl 'http://192.168.1.100/color?c=red'
```

### `/state`

Dump the current light state and all known agents.

```bash
curl 'http://192.168.1.100/state'
# Output:
# light: green
# claude: idle
# monitor: working
```

## Claude Code setup

The hooks fire on Claude Code events and curl the device to keep it in sync.

1. **Merge the hooks block** into `~/.claude/settings.json`:
   - Open `hooks/claude-code-settings.json` (in this repo).
   - Copy the entire `hooks` object.
   - Paste it into your `~/.claude/settings.json` under the `hooks` key (create it if it doesn't exist).
   
2. **Replace the IP placeholder:**
   ```bash
   sed -i '' 's/YOUR_LIGHT_IP/<your.light.ip>/g' ~/.claude/settings.json
   ```
   Or edit by hand: find every `YOUR_LIGHT_IP` and replace with your device's IP (e.g., `192.168.1.100` or `semaphore.local`).

3. **Restart Claude Code** (quit and relaunch).

4. **Verify:**
   ```bash
   # Check if hooks are loaded (Claude Code must be running)
   /hooks
   ```

### How the hooks work

- **UserPromptSubmit** — when you hit enter, light turns red (Claude is "working").
- **PreToolUse** — when Claude is about to call a tool, light stays red OR goes yellow after 2s if waiting on your permission.
- **PostToolUse** — tool finished, light goes back to red (Claude is working on the response).
- **Notification** — Claude Code needs your approval (permission prompt), light turns yellow.
- **Stop** — Claude stops or hands off to you, light goes green (if no other agents are active).
- **SessionEnd** — Claude Code exits, Claude agent is marked "gone".

### The early-yellow heuristic

Claude Code emits the `Notification` event ~6 seconds after a permission dialog appears (measured 6048–6053ms on v2.1.198). While you're reading and deciding, the light stays red, which looks like Claude is busy—confusing.

The **PreToolUse hook sets a 2-second timer**: if the tool hasn't completed 2 seconds later, it turns the light yellow (signaling "waiting on you"). When PostToolUse fires (tool done), it immediately resets to red.

**Trade-off:** tools that legitimately take >2 seconds to run will show a false yellow while they're executing. Tune this by editing the `sleep 2` in the PreToolUse hook if it bothers you.

Logs are written to `/tmp/semaphore_hooks.log` for debugging. Delete the `echo` parts in the hooks if you want silent operation.

## Multi-agent mode

Anything that can run `curl` can report to the light. The light aggregates all agents:

```bash
# Your custom monitor script, Python app, etc.
curl 'http://192.168.1.100/set?agent=my_monitor&state=working'
```

Or use the serial fallback (no network):

```bash
# Connect Nano over USB, send at 115200 baud:
# "R" / "Y" / "G" / "O" for manual red/yellow/green/off
# "<agent> working|waiting|idle|gone" for state updates
```

## Gotchas

### The pin-numbering trap
Already covered above: the D2 pad doesn't talk to NeoPixel correctly. Use the pin scanner sketch if LEDs stay dark.

### WiFi latency without WiFi.setSleep(false)
If you remove the `WiFi.setSleep(false)` line from the firmware, expect ~5 second lag between hook and light change. The line disables the modem's power-save mode—tiny power draw for a desk device, massive difference in responsiveness.

### The 6-second Notification delay
Claude Code's `Notification` event fires about 6 seconds after a permission prompt appears. This is why the hooks use a 2-second early-yellow timer: to show you're waiting *before* Claude Code tells the light you're waiting. It's a workaround for a known event-timing issue in Claude Code v2.1.198.

### Stick mounting orientation
The Printables model has two "mounting" options. If your LEDs end up inverted (top light is green instead of red), swap `RED_LEDS` and `GREEN_LEDS` in the code and re-flash.

## Credits

**Idea:** [Reddit post by u/wssssssh](https://www.reddit.com/r/ClaudeCode/comments/1ue5inx/i_built_a_status_light_for_claude_code_do_you/)  
**Housing design:** [Mofantastico](https://www.printables.com/social/324370-mofantastico/models) — 3D model 864750  
**Built with:** Heavy AI assistance ("vibe coded, human debugged")

## License

MIT. See [LICENSE](LICENSE).

---

Enjoy your desk light. It's genuinely useless but delightfully pointless. 🚦
