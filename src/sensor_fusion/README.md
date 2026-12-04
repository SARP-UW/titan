# sensor fusion

This folder is the sensor fusion library. it takes the IMU and baro readings titan already does every loop and turns them into two things: where the rocket is (height, vertical speed, and how sure we are about both), and what phase of flight it's in (launch, burnout, apogee, landing). 

Right now it flies in **shadow mode**, so it runs and logs what it would've done, but it doesn't control (or break) anything. titan keeps doing exactly what it did before.

everything's in scaled integers, and no division by zero anywhere.

## how it works

**the filter.** it's a small Kalman filter with 3 states: height, vertical velocity, and the accel's bias (the little offset every accelerometer has). every IMU sample it *predicts*: take the accel along the nose, subtract gravity and the bias, and move height and speed forward. every baro sample it *corrects*: turn pressure into height and pull the estimate toward it, weighted by how much it trusts each one. it also keeps track of its own uncertainty, which is where the "give or take" numbers come from.

on top of that there's a few 'safety' things:
- **the gate.** if a baro reading is way off from where the filter thinks we are (like 1 in 1000 odds), it gets thrown out. if the gate keeps throwing everything out for 2 s, it's probably the filter that's lost, so it widens its uncertainty and lets the baro back in.
- **Mach lockout.** near Mach 1 the shock waves mess with the baro and it can read hundreds of metres wrong, so we ignore it above 0.7 Mach and only trust it again under 0.5.
- **dead IMU.** sitting on the pad the accel has to read 1 g. if it reads under half a g for a second, it's dead, and the baro drives everything from then on. it can come back to life too, but only on the pad.
- **pad calibration.** while armed and sitting still, it averages the accel and pressure so it knows what "zero" looks like before launch. kinda like zeroing a scale.

## the files, generated descriptions:

| file | what it does |
|---|---|
| `sf_titan_glue.h` | the one header titan includes. takes titan's sensor structs and calls into `sf_titan.c` |
| `sf_titan.h` / `sf_titan.c` | the glue: IMU counts to real units, rotating the IMUs into rocket axes, averaging the 2 IMUs and 2 baros, skipping any that failed |
| `sf_titan_port.c` | the on-board bit: the one global instance, and the clock (the M7's cycle counter) |
| `sf.h` | the library's public API and all the structs, including the output ones |
| `sf.c` | setup (turns the vehicle sheet into internal settings) and the getters titan reads |
| `sf_imu.c` | every IMU sample: pad calibration, the dead-IMU check, and the predict step |
| `sf_baro.c` | every baro sample: pressure to height, the Mach lockout, and the gated update |
| `sf_log.c` | the full readout and phase/event names, for logging. nothing calls it yet, so the linker drops it |
| `sf_core.h` | helpers the `sf*.c` files share with each other. titan never touches it |
| `sf_vert.h` / `sf_vert.c` | the actual Kalman filter (predict, baro update, zero-velocity update on the pad) |
| `sf_events.h` / `sf_events.c` | the flight phase state machine and the event checks |
| `fx.h` / `fx.c` | the integer math: 128-bit multiply-divide, square root, the pressure-to-height curve |
| `fx_tables.c` | lookup tables for that curve (generated, don't edit by hand) |
| `sf_common.h` | status codes and the check macros everything uses |

## what titan reads

titan calls `sf_titan_get_nav(&nav)` and `sf_titan_get_flight(&flight)`. if `valid` is 0, ignore the rest, it's still calibrating.

**`sf_nav`**, where we are:

| field | units | what it is |
|---|---|---|
| `valid` | 0/1 | 0 until the pad calibration's done |
| `h_mm`, `sigma_h_mm` | mm | height above the pad, give or take (1-sigma) |
| `v_mms`, `sigma_v_mms` | mm/s | vertical speed (up is +), give or take |
| `a_mms2` | mm/s² | vertical accel the filter used (0 under chutes) |
| `p_descending_ppm` | ppm | how sure it is we're going down (500000 = 50%) |
| `baro_ok` | 0/1 | baro's trusted right now (0 near Mach 1) |
| `imu_ok` | 0/1 | 0 if the IMU's dead and everything's baro only |

**`sf_flight`**, what's happening:

| field | what it is |
|---|---|
| `phase` | SAFE, ARMED, BOOST, COAST, DESCENT or LANDED |
| `descending` | 1 once apogee's been called |
| `p_descending_ppm` | same as in `sf_nav` |
| `apogee_votes` | which of the 3 apogee checks agreed (bits) |
| `events[4]` | launch, burnout, apogee, landing. each has `occurred`, `t_detect_us` (when we were sure), `t_est_us` (when it really happened, looking back) and `h` |

## how each event gets called

the phases only go one way, SAFE → ARMED → BOOST → COAST → DESCENT → LANDED, so an event can only happen in the right phase, and can't happen twice. like, velocity is zero on the pad too, but apogee can only get called from COAST. every check also has to hold for a bit, so one noisy reading can't trigger anything. a "bit" is defined thru sim testing.

apogee gets checked with a "2 of 3" confirm. the others are basically a main check plus a confirmation or a backstop, so no single sensor can trigger it or freeze it alone.

| event | main check | confirmation | backstop |
|---|---|---|---|
| **launch** | accel along the nose over half the liftoff accel from the vehicle sheet, for 0.1 s | baro sees 10 m of climb within 2 s (so carrying the rocket around can't launch it) | dead IMU: baro climb alone, held 0.1 s |
| **burnout** | accel along the nose goes ≤ 0 (drag beats thrust), for 0.05 s | — | max burn time runs out (1.5× the nominal burn) |
| **apogee** | any **2 of 3**: filter is sure v < 0 (v + 2σ < 0, for 0.1 s) · baro dropped 3 m below its peak · timer passed burnout + v/g + 2 s | | the timer vote is the backstop |
| **landing** | accel reads a steady 1 g | baro height steady within 2 m | all held 5 s. dead IMU: steady baro alone |

## one flight, start to finish

one simulated 30k ft flight through the integer code. the dashed line is the truth, gray is the raw baro on its own, and orange is what sf said. the dotted lines are each event: blue is when it really happened, orange is when sf called it.

![whole flight](graphs/timeline_whole.png)

![launch to apogee](graphs/timeline_ascent.png)

![velocity](graphs/timeline_velocity.png)

## monte carlo

200 randomized 30k ft flights, run through this exact code. every flight gets randomized: thrust, burn time, drag, wind, rail angle, chute sizes, sensor noise and lag, how bad the transonic baro error is, and a pad thermometer that's off by about 1 K. the filter only uses the vehicle sheet, which in this case is also roughly generated until we get the proper simulator running with our rocket's specs.

note that this was run with an IMU rate of 400 Hz, though the actual may be 10 hz. This means that all the event detections will be noticeably slower (unless we speed up our IMU rate)

all 200 flights got all 4 events, apogee was **never called early** (that'd fire a chute going up), and it's always called within a second after the real one, see:

![summary](graphs/summary.png)

![detection delay](graphs/detection_delay.png)

launch takes about 1 s cuz it waits for the baro to see 10 m of climb, and landing about 5 s cuz it has to sit still that long on purpose. there is room for improvement!

![apogee delay](graphs/apogee_delay.png)

![apogee height](graphs/apogee_height.png)

apogee height lands within about ±75 m at 5 to 12.5 km, and most of that is the pad thermometer being off in this case of the sim. the weak spot is mid-flight height: this filter can't see tilt, so on flights that arc over hard the height drifts through Mach 1 (worst was about 720 m off, median about 245 m) before the baro pulls it back after the lockout. the full filter with attitude is what fixes that.

## todo

- [ ] fill in the IMU range and how each IMU sits on the board (top of `sf_titan.c`)
- [ ] fill in the vehicle sheet (`sf_config_default` in `sf.c`)
- [ ] get the baro driver giving Pa instead of mbar
- [ ] double check the loop rate (`TITAN_LOOP_MHZ`)
- [ ] do a full titan build and make sure it links
- [ ] bench test on the board: clock runs, `valid` turns on, tilting it moves the right axes
- [ ] time how long one step takes on the board
- [ ] log our outputs to flash so we have something to compare after a flight
- [ ] fly in shadow mode and compare against the altimeters
- [ ] full filter with attitude (fixes the tilt drift)
- [ ] parachute deployment detection
- [ ] landing site prediction
