# Case for the ESP32-S31-Function-CoreBoard-1, an InnoMaker AMP Pro Mini amplifier and a Waveshare 8Ω 5W speaker

A 3D-printed case for Tape Deck on the board that has no screen.

**Not printed yet.** Print `fit-test.3mf` first (about 53 g) and go through [what it should show](#what-the-fit-test-should-show).

## What it holds

It is made for exactly these parts. Others won't fit without changing the sizes in `source/`.

| Part | Which one | Where it goes |
|---|---|---|
| Board | [Espressif **ESP32-S31-Function-CoreBoard-1**](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp32-s31-function-coreboard-1/user_guide.html), 65 x 55 mm | In the back of the case |
| Speaker, one | [Waveshare **8Ω 5W Speaker**](https://www.waveshare.com/8ohm-5w-speaker.htm), SKU 14595, 100 x 45 x 21 mm, two cones in one plastic box | In the front, under the cassette, plugged into the board |
| USB memory stick | Drawn with a Samsung BAR Plus, 15.5 x 12 mm. Smaller ones fit too, if enough stands out to grip | In the board's USB-A socket, through the left side |
| Amplifier | InnoMaker **AMP Pro Mini** hat (Infineon MA12070P, "2x80W"), 65 x 30 x 28.5 mm | Beside the speaker, jack and green terminals at the right side. Joined to the board by jumper wires only, [see below](#wiring) |

**It does not fit** the boards with a screen, such as the ESP32-S31-Korvo-1 or Waveshare's touch boards.

| | |
|:---:|:---:|
| ![The closed case: a cassette on top whose reels are the speaker grille, and the amplifier's vents beside it](pictures/closed.png)<br>Closed | ![The same without its top: the board, the speaker, the amplifier and the memory stick, each named](pictures/inside.png)<br>Without its top: what goes where |

## The design

- 146 x 131 x 41 mm, for one color: a life-size cassette whose two reels are the grille over the speaker's two cones, a sloped row of piano-key shapes in front (relief only), ribbed vents.
- **PLAY** is a real key. It presses BOOT: short is play or pause, long is stop, 3 s forgets the Wi-Fi networks. **Reset** is a pinhole behind it, since a restart can hang the stick.
- Lamp opening over the RGB LED, five small holes over the microphone.
- Left side: one opening for the memory stick, with the Ethernet socket beside it. The sockets end flush with the board, so they lie about 3 mm behind the outside of the wall. The opening is wide enough for the stick's body and for fingertips. Back: USB-C debug port, 14 x 9 mm. The UART USB-C port stays covered.
- The speaker sits on loose pegs and is pressed against the grille by foam.
- **Antenna:** it points to the right, into an empty part of the case. The board has plain pins instead of screws on that side, and the amplifier lies in the front corner, 43 mm from the board by the model.
- **Amplifier:** screwed to four posts under the top. On the right side are openings for its power plug and for wires to the green terminals, so bigger speakers can be connected from outside. A wide slot above lets a screwdriver reach the terminals' screws. It has vents above and below.
- The height comes from the amplifier: its socket reaches 14 mm below the board, and jumper plugs stand on the pins above it.

## Files

| File | What |
|---|---|
| `fit-test.3mf` | Port corner of the shell, board supports, PLAY key, speaker gauge, amplifier corner |
| `tapedeck-enclosure-plate-1.3mf`, `-plate-2.3mf` | The full print, on two plates of 220 x 220 mm, about 164 g |
| `stl/` | Each part by itself, lying as it is to be printed |
| `pictures/` | The pictures on this page |
| `source/` | Parametric source (Partdown, sizes as named `param` lines) and STEP files |

## Print settings (PETG)

- 0.4 mm nozzle, 0.2 mm layers (PLAY key 0.16 mm), 4 walls, 20 to 30 % infill.
- **No supports.** Shell with its face on the bed, bottom plate with its outside on the bed, PLAY key with its cap on the bed. A textured plate gives the face its finish.
- Use your filament's usual PETG temperatures. Print the outer walls slowly.
- If holes come out tight, use the slicer's elephant-foot compensation, about 0.15 mm.

## Hardware

- 3 screws M3 x 10 countersunk (front corners, back right corner)
- 4 screws M2.5 x 8 pan head, for the amplifier
- 2 screws M2.5 x 20 countersunk. They go through the bottom plate and the board, on the side of the sockets, into the shell
- Soft self-adhesive foam, 2 to 3 mm thick, two strips of up to 26 mm
- 9 jumper wires, socket to socket, 15 cm
- A supply of 9 to 24 V for the amplifier, 12 V and 2 A or more to begin with, with a 5.5 mm round plug
- 4 stick-on rubber feet, 10 mm. They also let air in from below.

## Wiring

**Never push the amplifier onto the CoreBoard.** Both have 40 pins, but in another order. Not tried with a real amplifier yet.

| CoreBoard, J2 | Amplifier, pin of the Raspberry Pi's 40 | What |
|---|---|---|
| 1 | 6 | Ground. First on, last off |
| 8 | 39 | Ground |
| 13 | 12 | I2S bit clock |
| 14 | 35 | I2S left/right clock |
| 15 | 40 | I2S data |
| 16 | 8 | /ENABLE |
| 17 | 10 | /MUTE |
| 18 | 3 | I2C data |
| 19 | 5 | I2C clock |

- Leave the amplifier's 5 V pins (2 and 4) free. The CoreBoard keeps its own USB-C supply.
- SDA and SCL may need 4.7 kΩ each to 3.3 V (J2 pin 35 or 36).
- **Green terminals**, from the jack's side: + supply, ground, Right +, Right -, Left +, Left -. Go by the print on the board. Use the round jack or the first two terminals for the supply, never both.
- InnoMaker doesn't say which way round the plug is. Check it with a meter against the + and ground terminals.
- Plug the supply in first, then switch it on at the wall. InnoMaker warns that plugging in under power can destroy the chip.
- **The built-in speaker stays on the CoreBoard's own speaker plug**, so the deck plays without external speakers. Never connect it to the amplifier as well.
- **External speakers** (4 to 8 Ω) go on the green terminals. The firmware for the amplifier, which is still being worked on and not in this repository yet, plays through them when the amplifier has power, and through the built-in speaker when it has none. So switch the amplifier's supply on only with speakers connected: otherwise the deck plays, but nothing is heard. Not tried yet.

## Assembly

1. Lay the shell on its face. Drop the PLAY key into its guide, cap first. It should slide freely.
2. On the table, with no power: put the nine jumper wires on both boards. Once the boards lie in the case, their pins can't be reached.
3. Set the speaker on its four pegs, cones toward the grille.
4. Lay the amplifier face down on its four posts, jack and terminals toward the right side, and fix it with the four M2.5 x 8 screws.
5. Plug the speaker into the CoreBoard, and lay the board face down on its four posts, sockets toward the left side. Keep the wires in front of the PLAY key, away from the antenna at the back.
6. Stick the foam on the two bars of the bottom plate. They press the speaker against the grille.
7. Lower the bottom plate. Its two pins go through the board's holes on the antenna side. Don't force it.
8. The two long M2.5 screws first, then the three M3 screws, all just snug. Add the feet.

## Dimensions

**From a source**

| What | Value | Source |
|---|---|---|
| Board outline, hole positions | 65 x 55 mm, 58 x 48 mm | Espressif dimension drawing |
| Mounting holes | 3.0 mm | Espressif drill chart |
| Antenna beyond the board's edge | 6 mm | Espressif drawing |
| Positions of ports, buttons, LED, microphone | read off the same drawing | Espressif DXF/PDF |
| Speaker | 100 x 45 x 21 mm | Waveshare page |
| Memory stick (Samsung BAR Plus) | 15.5 x 12 x 40 mm | Samsung, sister model |
| Amplifier | 65 x 30 mm, 28.5 mm high, 14 mm of it below the board | InnoMaker's product pictures |
| Amplifier's holes | 58 x 23 mm, 2.75 mm | Raspberry Pi Zero, whose outline it has |
| Amplifier's jack and terminals | centers 18.5 and 43 mm from the board's end | read off a product photo, so only about 1 mm exact |

**Measured by the owner:** speaker holes 90 x 36 mm between centers, 6 mm across, rings 2 mm thick and 9 mm behind the front; long back edges bevelled 7.5 mm wide each, which leaves 30 mm flat. USB-A socket flush with the board's edge and 13.8 mm high from the board's top, board 1.6 mm thick. BOOT button 2.2 mm high.

**Still to verify with calipers before the full print** (name of the size in the source, value used)

1. Small memory stick, when it arrives: how far it stands out of the socket. About 3 mm of that disappears in the opening. If under 6 mm is left to grip, the wall needs a deeper finger scoop.
2. Ethernet socket, height above the board: must be under 15 mm
3. Amplifier: center of the jack from the board's end (`jack_at` 18.5 mm), start of the green terminals (`clamps_at` 28 mm), socket below the board (under 14.7 mm, `amp_stand`)
4. Speaker's real length, width and depth: `spk_l` 100, `spk_w` 45, `thick` 21 mm
5. Distance between the centers of the two cones: `cone_gap` 43 mm, from a photo
6. Housing of the USB-C plug: must be under 13.5 x 8.5 mm

The PLAY key has room for a BOOT button up to about 3 mm high (`button_h`); a taller one would be held pressed.

## What the fit test should show

- The board lies flat on the four posts, the plate's pins go through its holes, and both sockets show in the side opening.
- The memory stick goes in fully without touching the opening's edges, and can be pulled out.
- The USB-C cable goes in fully.
- The PLAY key clicks the button and comes back. The LED shows through the lamp opening, and a pin reaches Reset.
- The speaker drops into the gauge over its pegs, and the two rings frame the cones.
- The amplifier lies flat on its four posts. Its plug goes in fully, the terminals show in the three windows, and a screwdriver reaches their screws through the slot.
