# Test plan (these 6 tests are also the demo)

Setup for every test: T1 driver (`./run_supervised.sh -t 1000 -p 60`), T2 `./imu_monitor -c`, T3 `./safety_client`, T4 for commands.

| # | Test | Steps | Pass when |
|---|---|---|---|
| 1 | Normal run | Start T1–T3, wait 10 s | Monitor shows `RUN wd-armed`, irq rising, jitter shown, samples change; client prints `MOTOR ON` |
| 2 | CPU stress, high prio | T4: `./fault_injector clear` then `./fault_injector stress 4 10 20` | Overruns stay ~0; max jitter stays small. **Save the numbers.** |
| 2b | CPU stress, low prio (contrast) | Stop T1 (Ctrl-C twice), restart with `-p 5`, repeat test 2 | Overruns and max jitter clearly higher than test 2. **Save the numbers.** Restart with `-p 60` afterwards |
| 3 | Threshold trip | T4: `./fault_injector spike` | Monitor `LOCKOUT THRESHOLD_TRIP`; client `MOTOR OFF`. Then `./fault_injector reset` → back to RUN/MOTOR ON |
| 4 | Client crash | T4: `slay -9 safety_client` (or `kill -9 <pid>` from `pidin`). T3 is the watchdog owner, so it is the client that dies | Immediately `LOCKOUT CLIENT_GONE` (no 200 ms wait: kernel closes the fd → `io_close_ocb`). Then `./fault_injector reset`, restart T3 |
| 5 | Client hang | Stop T3 (this alone causes `CLIENT_GONE`), then T4: `./fault_injector reset`, then `./fault_injector stall` | After ~1 s of normal kicks + 200 ms: `LOCKOUT WATCHDOG_TIMEOUT`. Ctrl-C T4, reset, restart T3 |
| 6 | Driver crash | T4: `slay -9 vdev_imu` (or `kill -9 $(pidin -f a -P vdev_imu)`, or find pid with `pidin`) | T1 prints restarting; T2 prints `driver restarted, reconnected`; T3 prints MOTOR OFF then reconnected / MOTOR ON. QNX keeps running |

Notes
- Lockout reason is latched: only the **first** trigger is recorded until `reset`. So always `reset` between tests 3, 4 and 5, otherwise a later test shows the earlier reason.
- Stopping T3 with Ctrl-C closes its fd → `CLIENT_GONE`. That is correct behaviour; it is why test 5 starts with a reset, and why test 4 uses `kill -9` on the live client.
- `fault_injector crash` / `stall` also work as client-death/hang sources, but only when T3 is not running (they need to own the watchdog).
- Tests 2/2b: if you see unexpected `WATCHDOG_TIMEOUT` under stress, the client was starved too; re-run with T3 stopped, or `./safety_client 20`.
- Extra checks: `pidin | grep vdev` (thread priorities visible), run for 10 minutes to check stability, `showmem` / `pidin mem` before and after to check no memory growth.
