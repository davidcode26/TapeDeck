# Case for the ESP32-S31-Function-CoreBoard-1 and a Waveshare 8Ω 5W speaker

A 3D-printed case for Tape Deck on the board that has no screen.

**Not printed yet.** Print `fit-test.3mf` first (about 34 g) and go through [what it should show](#what-the-fit-test-should-show).

## What it holds

It is made for exactly these parts. Others won't fit without changing the sizes in `source/`.

| Part | Which one | Where it goes |
|---|---|---|
| Board | [Espressif **ESP32-S31-Function-CoreBoard-1**](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp32-s31-function-coreboard-1/user_guide.html), 65 x 55 mm | In the back of the case |
| Speaker, one | [Waveshare **8Ω 5W Speaker**](https://www.waveshare.com/8ohm-5w-speaker.htm), SKU 14595, 100 x 45 x 21 mm, two cones in one plastic box | In the front, under the cassette |
| USB memory stick | Drawn with a Samsung BAR Plus, 15.5 x 12 mm. Smaller ones fit too, if enough stands out to grip | In the board's USB-A socket, through the left side |
| Power bank, optional | Baseus **EnerFill FC11**, 20000 mAh, 45 W, 111 x 68 x 32 mm | In a cradle of its own, beside the case |

**It does not fit** the boards with a screen, such as the ESP32-S31-Korvo-1 or Waveshare's touch boards.

| | |
|:---:|:---:|
| ![The closed case: a cassette on top whose reels are the speaker grille, and the power bank in its cradle](pictures/closed.png)<br>Closed, with the power bank in its cradle | ![The same without its top: the board, the speaker, the memory stick and the power bank, each named](pictures/inside.png)<br>Without its top: what goes where |

## The design

- 112 x 131 x 29 mm, for one color: a life-size cassette whose two reels are the grille over the speaker's two cones, a sloped row of piano-key shapes in front (relief only), ribbed vents.
- **PLAY** is a real key. It presses BOOT: short is play or pause, long is stop, 3 s forgets the Wi-Fi networks. **Reset** is a pinhole behind it, since a restart can hang the stick.
- Lamp opening over the RGB LED, five small holes over the microphone.
- Left side: one opening for the memory stick, with the Ethernet socket beside it. The sockets end flush with the board, so they lie about 3 mm behind the outside of the wall. The opening is wide enough for the stick's body and for fingertips. Back: USB-C debug port, 14 x 9 mm. The UART USB-C port stays covered.
- The speaker sits on loose pegs and is pressed against the grille by foam.
- **Antenna:** it points to the right, into an empty part of the case. Nearest added metal is a case screw, about 29 mm away by the model. The board has plain pins instead of screws on that side.
- **Power bank:** separate cradle. The bank (about 362 g) weighs more than the board and speaker together and is as long as the case is wide, and a built-in cup would put its cells near the antenna. Stand it on the left, the side of the stick.

## Files

| File | What |
|---|---|
| `fit-test.3mf` | Port corner of the shell, board supports, PLAY key, speaker gauge |
| `tapedeck-enclosure-plate-1.3mf`, `-plate-2.3mf` | The full print, on two plates of 220 x 220 mm, cradle included |
| `stl/` | Each part by itself, lying as it is to be printed |
| `pictures/` | The pictures on this page |
| `source/` | Parametric source (Partdown, sizes as named `param` lines) and STEP files |

## Print settings (PETG)

- 0.4 mm nozzle, 0.2 mm layers (PLAY key 0.16 mm), 4 walls, 20 to 30 % infill; cradle 3 walls, 15 %.
- **No supports.** Shell with its face on the bed, bottom plate with its outside on the bed, PLAY key with its cap on the bed. A textured plate gives the face its finish.
- Use your filament's usual PETG temperatures. Print the outer walls slowly.
- If holes come out tight, use the slicer's elephant-foot compensation, about 0.15 mm.

## Hardware

- 3 screws M3 x 10 countersunk (front corners, back right corner)
- 2 screws M2.5 x 20 countersunk (16 mm also works). They go through the bottom plate and the board, on the side of the sockets, into the shell
- Soft self-adhesive foam, 2 to 3 mm thick, two strips of up to 30 mm
- 4 stick-on rubber feet, 10 mm. They also let air in from below.

## Assembly

1. Lay the shell on its face. Drop the PLAY key into its guide, cap first. It should slide freely.
2. Set the speaker on the four pegs, cones toward the grille.
3. Coil the spare speaker wire in the hollow behind the key row and lead the plug along the right-hand wall. Keep it out of the back right area (antenna).
4. Plug the speaker into the board. Lay the board face down on its four posts in the shell, sockets toward the side opening.
5. Stick the foam across the flat middle of the speaker's back, near its ends, not on the slanted edges.
6. Lower the bottom plate. Its two pins go through the board's holes on the antenna side. Don't force it.
7. The two long M2.5 screws first, then the three M3 screws, all just snug. Add the feet.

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
| Power bank | 111 x 68.4 x 32.3 mm, 362 g | ChargerLAB teardown of a sister model. Baseus's own page could not be read |

**Measured by the owner:** speaker holes 90 x 36 mm between centers, 6 mm across, rings 2 mm thick and 9 mm behind the front; long back edges bevelled 7.5 mm wide each, which leaves 30 mm flat. USB-A socket flush with the board's edge and 13.8 mm high from the board's top, board 1.6 mm thick. BOOT button 2.2 mm high.

**Still to verify with calipers before the full print** (name of the size in the source, value used)

1. Small memory stick, when it arrives: how far it stands out of the socket. About 3 mm of that disappears in the opening. If under 6 mm is left to grip, the wall needs a deeper finger scoop.
2. Ethernet socket, height above the board: must be under 17 mm
3. Solder joints below the board: must be under 5 mm (`stand`)
4. Speaker's real length, width and depth: `spk_l` 100, `spk_w` 45, `thick` 21 mm
5. Distance between the centers of the two cones: `cone_gap` 43 mm, from a photo
6. Housing of the USB-C plug: must be under 13.5 x 8.5 mm
7. Power bank's thickness and length: `bank_t` 32.3, `bank_l` 111 mm

The PLAY key has room for a BOOT button up to about 3 mm high (`button_h`); a taller one would be held pressed.

## What the fit test should show

- The board lies flat on the four posts, the plate's pins go through its holes, and both sockets show in the side opening.
- The memory stick goes in fully without touching the opening's edges, and can be pulled out.
- The USB-C cable goes in fully.
- The PLAY key clicks the button and comes back. The LED shows through the lamp opening, and a pin reaches Reset.
- The speaker drops into the gauge over its pegs, and the two rings frame the cones.
