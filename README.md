# Kleur for the OP-1 Field

A multi-effect for the OP-1 Field: four modules in a row (colour, motion, space, wear), each on or off, each with five effects to choose from. It shows up in the unit's own lists of effects, with a page of its own.

It is a pack for [open-field](https://github.com/LaP0573/open-field): one file, [`kleur.pack`](kleur.pack), that you copy onto the unit like a sample.

**Unofficial, and at your own risk.** open-field changes the firmware of your unit; read its [NOTICE](https://github.com/LaP0573/open-field/blob/main/NOTICE.md) and its [guide](https://github.com/LaP0573/open-field/blob/main/docs/guide.md) first. A pack runs inside the firmware and can read and write the files on the unit. This pack is not made or endorsed by Teenage Engineering.

## What Kleur is

Kleur ("colour" in Dutch) is a multi-effect by BARNIR, written as a plug-in for a DAW. It sends a sound through four modules, one after the other:

1. **colour** drives or lifts it,
2. **motion** makes it move,
3. **space** puts an echo or a reverb behind it,
4. **wear** makes it sound used: filtered, pressed, or like a tape that has seen better days.

Each module has five effects and plays one of them at a time, so one sound can be overdriven, wobbling, echoing and worn at once, in any combination of the twenty.

This pack is that chain written again for the OP-1 Field, with the unit's four knobs on the four modules. You do not need the plug-in or a computer to use it: once the file is on the unit, the effect is there.

| Knob | Module | Its five effects |
| --- | --- | --- |
| blue | colour | `drive` an overdrive · `glow` a soft compressor with a lift · `fuzz` · `sing` a filter in feedback that starts to sing on a note · `bloom` every note swells in |
| ochre | motion | `double` a second voice just beside the first · `vibrato` · `phaser` · `tremolo` · `shift` a pitch shifter, an interval up or down |
| grey | space | `bucket` a dark, wobbling echo · `tape` a tape echo · `plate` a plate reverb · `scatter` throws pieces of the last seconds back, some higher, some reversed · `reverse` plays the last beat backwards |
| red | wear | `filter` · `press` a compressor that starts to overdrive · `warble` a worn tape: wow, flutter, dull, dropouts · `fault` a machine that gives up: stutters and stops · `static` interference on the line |

## What you need

- **An OP-1 Field** (not the original OP-1) on **OS 1.7.3**.
- **open-field on that unit**, base 49 or later: the start screen says `1.7.3 - open-field 0.31` or a higher number. open-field's [install page](https://lap0573.github.io/open-field/) puts it on, and its [guide](https://github.com/LaP0573/open-field/blob/main/docs/guide.md) says what that asks of you and what can go wrong. Read it first: installing open-field is the risky part, and it is your decision.
- **A computer and a USB cable**, to copy one file. Windows, a Mac or Linux.
- **[`kleur.pack`](kleur.pack)** from this repository (press the download button on its page). It is 51 KB.

Nothing else. You do not have to build anything; the rest of this repository is the source the file was built from.

## Install

**From open-field's install page** (any computer; on a Mac this is the only way):

1. Switch the unit on as usual, plug it in, open [the install page](https://lap0573.github.io/open-field/) in Chrome or Edge and press **connect**.
2. In the packs section, press the **+** at the end of the list and pick `kleur.pack`.
3. Send the change. The unit asks on its own screen: T1 confirms.

**Or by hand**, on a computer that shows the unit as a drive:

1. Put the unit in its disk mode (shift + COM, then T4).
2. Copy `kleur.pack` into the folder `packs`, beside `base.pack`.
3. Leave the disk mode and switch the unit off and on.

**To remove it:** delete `kleur.pack` from `packs` and restart. **If the unit does not start:** hold the help key while you switch it on. No pack is read then, and you can delete the file in the disk mode.

## Use

On a synth or a drum sound, press shift + T3 and pick `kleur` in the list of effects. For the master, pick it in the mixer's list of effects. T3 then shows its page: a column for each module, above its knob.

| | |
| --- | --- |
| **Turn a knob** | The module's amount: how hard `drive` drives, how fast `vibrato` moves, how long `tape` echoes. These are the effect's own four values: the unit's LFOs can move them and the unit saves them. |
| **Click a knob** | The module on or off. A module that is off costs no processing time. |
| **Shift + click** | The module's next effect. |
| **Shift + turn** | The module's second value, `tone` on the page. |

A new sound starts with `drive` and `tape` on. Which modules are on, their effects and their tones are kept with each sound and with the master, in the unit's own files.

If the sound clicks or drops out, too much is on at once: switch a module off ([Cost](#cost)).

## Status

**Version 6.** What has and has not run on a unit:

- Versions 2 to 5 ran on one unit, the author's: the page, its clicks and turns and the kept settings worked. With three or four modules on they took more processor time than the pack declares: version 5 took 127,000 cycles a block on average in one setting.
- Version 4 holds its level ([below](#never-louder-than-it-went-in)); version 5 shows the names of the modules and effects as the plug-in has them.
- Version 6 does the same work in about a third less time ([Cost](#cost)). Its sound code ran on that unit in a measuring pack: every effect by itself and three chains, more than a thousand blocks each. An earlier build of version 6 played there as the effect, and took 99,000 cycles in the setting that took 127,000 before.
- **The build in this repository has not been played as the effect on a unit yet.**

## How it differs from the plug-in

- **Space follows the tempo**, as the unit has it: open-field tells an effect how long a beat is, not where it falls.
- **The times of space are parts of the beat.** The amount picks one of six divisions of the beat (1/4, 1/3, 1/2, 3/4, 1, 1½), as the plug-in does with sync on. For `plate` it is the length of the reverb.
- **No fifth slot, no looper, and no mix knob per module.** A module is in or out.
- **Chance starts on a block boundary.** A dropout of `warble`, a stutter of `fault`, a burst of `static`, a throw of `scatter`: within 1.5 ms, not on the sample.
- **`scatter` has six voices**, not twelve.
- **`fault`, the stutter**, really repeats a slice here. In the plug-in the read place moves along with the write place, so one sample is held instead. That looks like a slip; this is the intended form.
- **It never comes out louder than it went in** ([below](#never-louder-than-it-went-in)).
- **No tails.** Switch the effect off and an echo or a reverb is gone at once.

## How close it is

The same test music was sent through each module of this pack and through the plug-in's own sound code, and level and tone compared. For all twenty effects the level is within 0.3 dB. The energy in each of five frequency bands is within 0.6 dB, except `sing` (1.0 dB between 3 and 8 kHz) and `warble` (3.6 dB less above 8 kHz, the price of its lighter read). It is not, and cannot be, the same sample for sample: it works in fixed point, an LFO is worked out once a block, and chance falls differently.

That was measured before the level was held (version 3), one module at a time. The tool that does the comparison needs the plug-in's source, which is not public, so it is not in this repository.

## Cost

The base lets an effect declare at most 84,000 processor cycles a block of 64 frames. It switches the effect off at a place when eight blocks in one second take more than twice what it declared (the page then says `switched off`; pick the effect again to give it another go).

What each effect takes, in thousands of cycles a block. Measured on a unit, with a measuring pack that runs every effect by itself on a made-up signal and times each block with the processor's cycle counter; the number is the least of 64 blocks. In real use, on a unit that is busy with more, count on some percent more.

| colour | | motion | | space | | wear | |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `drive` | 14.1 | `double` | 12.5 | `bucket` | 16.7 | `filter` | 16.0 |
| `glow` | 12.5 | `vibrato` | 18.0 | `tape` | 21.7 | `press` | 14.9 |
| `fuzz` | 12.3 | `phaser` | 20.6 | `plate` | 30.7 | `warble` | 17.3 |
| `sing` | 18.9 | `tremolo` | 2.1 | `scatter` | 10.0 | `fault` | 7.1 |
| `bloom` | 6.5 | `shift` | 30.2 | `reverse` | 10.2 | `static` | 1.2 |

A module that is off costs nothing. The chain itself adds about 1.4 for each module that is on: 5.6 with all four.

So add up what is on. `drive`, `phaser`, `tape` and `warble` together take 79,000 (measured as a chain: 79,300), inside what the pack declares. Of the 625 ways to have all four modules on, 570 stay inside it. Those that do not have `shift` or `plate` in them beside two or three other costly effects; the costliest of all, `sing`, `shift`, `plate` and `warble`, takes 102,000. Over what it declares, the sound may click or drop out on a busy unit. If it does, switch a module off or pick a lighter effect.

**How version 6 got there.** The same four effects took 119,000 in version 5.

- **The multiply.** Nearly everything here is a 32-bit number times a 16-bit factor. The compiler makes two 32-bit multiplies of that and passes the sum through its address registers; `src/vp.h` now writes it out for the Blackfin's own 16-bit multiplier. A check on the unit itself compared 20,000 products of the two forms: all the same. The PC test stops on any factor outside 16 bits, which the short form cannot take; that check found two.
- **`plate`.** Its thirteen delay lines lie in one ring with one mask, and a block is done in two short passes (the tank, then the mix) where it was one long loop. Its output is the same, bit for bit.
- **Reading a delay line** works out one place for the two or four frames it needs, where it worked out each. The same bits.
- **tanh** reads a table that holds both signs, so no sign is taken off and put back.
- **`shift`** works out its two windows at the ends of a block and draws them straight between, where it took two sines a frame.

Beside version 5, the output of version 6 differs by one or a few steps of 16 bits (76 dB or more under full scale). `sing` is the exception: it feeds itself back, so a step grows into another course of the same singing note (43 dB under).

**In real use.** One setting of the author's took 127,000 cycles on average with version 5 and 99,000 with an earlier build of version 6. Which modules were on was not logged. The line to look for in the unit's log is `effect: 'kleur' this period:`.

## Never louder than it went in

Drive, fuzz, a phaser or an echo on top of a sound make it louder: 3 to 6 dB at an ordinary level, 12 dB for `sing`. In a DAW there is room above full scale for that; on the unit there is not, and whatever follows the effect (the mixer, the master, the tape) is driven harder and distorts. So the effect measures what goes in and what comes out and turns its output down, slowly, by as much as it came out louder. It never turns it up, so `tremolo`, `bloom` and a filter still take level away. Both measurements rise in 0.2 s and fall over three seconds, so that a tail ringing on after the sound has stopped is not ducked.

`python tests/levels.py` measures it: a loud tone through every effect and through the chain. The chain comes out 0.5 to 1 dB under its input; a single `drive`, `fuzz` or `sing` up to 1 dB over, because a squashed sound carries more power at the same average size. This is the one place where the pack means to differ from the plug-in's sound.

## No clicks at a switch

Nothing switches at once. A module that comes on fades in over 9 ms, and its input fades in with it, so that an echo or a delay line does not start recording in the middle of a wave. A module that goes off fades out; one that gets another effect fades out, changes, and fades in. A turned knob moves its gains through the block instead of stepping at its start.

`python tests/clicks.py` measures this: a smooth tone through every effect while it is switched, changed and turned, and the sharpest bend in the output around each change compared with what the effect makes by itself. Every switch comes out at about 1 (nothing added), at most 5. What stays high is the nature of the effect: the time of `bucket` and `tape` glides like tape that changes speed, `shift` jumps between intervals, and `fault`, `static` and `scatter` jump on purpose.

## Build it yourself

Only if you want to change it. You need Python 3 and a checkout of open-field with `open-xy` and the Blackfin toolchain in it (open-field's [docs/build.md](https://github.com/LaP0573/open-field/blob/main/docs/build.md) says how). This pack was built with open-field at commit `7470afb` (release 0.31).

```bash
python build.py --open-field ../open-field
```

That copies `src/` to `<open-field>/barnir/kleur/`, has open-field's tools write the card (`kleur_card.s`) from `src/recipe.json`, builds the pack into `out/kleur.pack` and prints what it holds. With open-field beside this repository, `--open-field` can be left out.

## Test on a computer

```bash
python tests/run.py                      # 32 bits with the real header, and 64 bits with AddressSanitizer and UBSan
python tests/run.py --render luisteren   # and a WAV of every effect, and of the chain, to listen to
python tests/clicks.py                   # a hunt for clicks at every switch
python tests/levels.py                   # how loud every effect and the chain come out
```

The test calls the same sources the way the base does, block by block. It checks every effect of every module (silence in gives silence out, a loud signal with the knobs in every corner wraps nothing, no factor leaves the range the unit's multiply takes), the chain with every setting moving, and the page: clicks and turns, settings kept, read back, and replaced when another sound is loaded. Nothing may write outside its working memory and no arithmetic may overflow. It needs clang++ (LLVM).

## What is where

| | |
| --- | --- |
| `kleur.pack` | The built pack, ready to copy |
| `src/kleur_chain.cpp` | The effect: the four modules in a row, the fades and the level |
| `src/kleur_colour.cpp`, `_motion`, `_space`, `_wear` | The modules |
| `src/kleur_page.cpp` | The page, its keys and knobs, and the settings it keeps |
| `src/vp.h`, `vp_grain.h`, `vp_plate.h`, `vp_page.h` | Shared building blocks: fixed-point arithmetic, tables for tanh and sine, filters, delay lines, voices, the plate reverb, the page's drawing |
| `src/recipe.json` | What the pack asks of the base; written by `tools/make_recipe.py` |
| `src/*_tables.h` | Tables, written by `tools/gen_tables.py` |
| `tests/` | The PC tests and a stand-in for the base's header |

The sound code keeps open-field's rules: no floating point, no division or remainder, no 64-bit multiply, no library, nothing large on the stack. `src/vp.h` says how. The comments in the module sources, the tests and the tools are still in Dutch.

Graan, BARNIR's granular micro-looper, is a pack too: [graan-op1](https://github.com/barnierg76/graan-op1).
