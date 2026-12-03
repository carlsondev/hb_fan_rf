# Remote protocol

The fans use the Rhine 7098T remote (FCC ID CHQ8BT7098T, 9 V battery, 4-position DIP switch). Everything below is confirmed on the real fans unless marked otherwise. Code: `components/hb_rf/include/hb_fan_frame.h` and `hb_fan_frame.c`.

## RF

- Carrier 303.9 MHz (`HB_CARRIER_HZ`). The FCC grant says 303.904 MHz. The Flipper captures were taken at 304.25 MHz and also decode cleanly.
- OOK. The CC1101 runs in asynchronous serial mode: the RMT peripheral drives GDO0 to transmit, and GDO2 outputs the demodulated signal while receiving.
- PATABLE 0xC0 (about +10 dBm).

## Line coding

Each bit is a high pulse followed by a low:

| Bit | High | Low |
|---|---|---|
| 1 | 735 us | 365 us |
| 0 | 365 us | 735 us |

After the 22nd bit's high pulse the line stays low for about 9.1 ms, replacing that bit's own low. The remote repeats the frame every 33 ms or so (about 47 times per press in the captures).

The real remote's lows actually pair with the next bit, so the receive decoder looks only at high pulse widths (long = 1). The fans accept the transmitter's high-then-complementary-low form as well.

## Frame (22 bits, first bit sent first)

```
bit:  0  1-3  4-7   8-13    14     15-16  17  18-21
      0  111  ADDR  111111  LIGHT  SPEED  1   CHECKSUM
```

- ADDR: the DIP code with switch 4 first. A remote set to 0001 sends `1000`.
- Bits 8-13: always `111111` so far. Possibly the light's dim level; untested.
- LIGHT (bit 14): 0 = light on, 1 = light off. Every frame carries the remote's whole state, so the light button resends the current speed with this bit flipped. None of the three fans has a working light, and they ignore the bit. The transmitter always sends 0.
- SPEED (bits 15-16), absolute, not "next":

| Code | Speed |
|---|---|
| `11` | off |
| `10` | high |
| `01` | medium |
| `00` | low |

The remote's fan button counts the code down: off, high, medium, low, off. Fans start from off at any speed; the Matter app still kick-starts low and medium with 3 s of high, which matches what the remote does.

## Checksum (bits 18-21)

```
checksum = (b0 + N(1..4) + N(5..8) + N(9..12) + N(13..16) + 8*b17 + 11) mod 16
```

N(i..j) is the 4-bit value of those bits, first bit as MSB. The formula was fitted to captures from two addresses (0001 and 1100). Frames it predicted for a third address (Greenhouse, 1001) work on that fan, and it matches every frame type received from the Living Room remote since.

## Fans

| Fan | DIP (switch 1 first) |
|---|---|
| Living Room | 0001 |
| Bedroom | 1100 |
| Greenhouse | 1001 |

The Greenhouse fan needs the transmitter close by (30 repeats from right under it worked); range to it from a central spot is why there is one bridge per fan.

## Known unknowns

- What bits 8-13 encode.
- Whether a remote press that the bridge misses happens often enough to matter. A received frame says what the remote asked for, not what the fan did, and the bridge never re-sends on its own.
