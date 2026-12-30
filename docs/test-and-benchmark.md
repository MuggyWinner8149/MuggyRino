# Test and Benchmark

Chatterino includes a set of unit tests and benchmarks. These can be built using CMake by adding the `-DBUILD_TESTS=On` and `-DBUILD_BENCHMARKS=On` flags respectively.

## MuggyRino long-session check on Mac

Run this against the packaged app before a release that changes chat, logging, or rendering.

```sh
caffeinate -i python3 .CI/muggyrino-soak.py /path/to/MuggyRino.app
```

The default run fills 1,000 messages of scrollback in each of 50 rooms, then replays three hours of chat at four messages per second per room plus periodic bursts. It uses a portable copy with a local chat server and synthetic animated emote. The report directory is printed when the run starts. Use `--seconds 20 --rooms 3 --scrollback 100` to check the setup quickly.

- `report.json` records the message count, the first gap or ordering issue, and the change in memory footprint between earlier and later samples.
- `samples.csv` shows the footprint, CPU time as a percentage of one core, and log backlog at each sample.
- During a long run, scroll back in the test window and note the top message. Switch tabs and check for the unread marker, then minimize and restore while that message is still in scrollback. Verify the same message is visible and the animated emote resumes.

Run the recovery checks separately.

```sh
python3 .CI/muggyrino-soak.py /path/to/MuggyRino.app --faults
```

The runner drops the test connection, checks message order after a burst and a forced restart, then temporarily blocks the log directory. It checks that the app saves the queued messages in order when the directory returns, even with no new chat. It also checks the log gap marker after the queue fills. Use `--observe-fault-seconds 60` to inspect the status and **Retry saving** button while the destination is offline. The runner writes the results to a separate `report.json`.

The Windows, macOS, and Linux package jobs run the focused log recovery checks before packaging. For a local build configured with `-DBUILD_LOG_RECOVERY_TESTS=On`, run `ctest --test-dir build --no-tests=error -R 'MuggyRino[.]ChatLogRecovery' --output-on-failure`.

## MuggyRino release checks

The [package workflow](../.github/workflows/build.yml) rehearses an upgrade on Intel and Apple silicon Macs, x64 and Arm64 Windows, and x86-64 and Arm64 Linux. It pins the previous public release, installs it with a fresh test profile, and opens two anonymous chats. After rejecting a deliberately incomplete package transfer, it opens the old version again, applies the complete package, and starts the new version twice. It compares the tabs, filters, read-only mode, theme, badge size, drafts, saved messages, and chat log order across those restarts. A failure stops publication and leaves a report with the relevant app logs.

To run the upgrade rehearsal in a manual all-platform package build, fill in **Optional verified GitHub owner/MuggyRino release repository** and use a candidate version newer than the public release. For a local Mac rehearsal, pass two verified disk images to `.CI/muggyrino-package-check.py`. The runner uses a temporary portable profile on a personal Mac.

To check two versions that are already public, run [MuggyRino profile upgrade](../.github/workflows/muggyrino-profile-upgrade.yml) from Actions with the two stable tags.

The rehearsal disables Qt’s regex JIT for published x86-64 AppImages up through v1.0.33 because those packages can crash at startup. It uses the packaged launcher’s settings for newer versions.

```sh
python3 .CI/muggyrino-package-check.py upgrade --platform macos \
  --previous /path/to/old.dmg --candidate /path/to/new.dmg \
  --version 1.0.35 --output /path/to/new-test-directory
```

The [chat and update workflow](../.github/workflows/muggyrino-ui-checks.yml) runs on pull requests and changes to `main`. It drives the Open channel picker, read-only composer, scroll, minimize/restore, and Jump to Live in the same test. The first failure keeps its CTest log and a screenshot when the test window is available.

The [long chat replay](../.github/workflows/muggyrino-chat-replay.yml) runs weekly against the public Mac bundle, Windows x64 portable ZIP, and Linux x86-64 AppImage. It replays three hours of chat in 50 rooms with periodic reconnects and records memory, CPU time, counts, and ordering. On v1.0.44 and later it also reports median and p95 time from queued typing and scrolling events to the first widget paint that sees the change. New builds start these measurements after scrollback warm-up, and judge scrolling relative to the live edge as messages arrive. A short run of each candidate package checks message delivery and both UI actions before publication. A manual run can pick an earlier stable tag or a shorter duration.

## Adding your own test

1. Create a new file for the file you're adding tests for. If you're creating tests for `src/providers/emoji/Emojis.cpp`, create `tests/src/Emojis.cpp`.
2. Add the newly created file to `tests/CMakeLists.txt` in the `test_SOURCES` variable (see the comment near it)

See `tests/src/Emojis.cpp` for simple tests you can base your tests off of.

Read up on http://google.github.io/googletest/primer.html to figure out how GoogleTest works.

## Building and running tests

```sh
mkdir build-tests
cd build-tests
cmake -DBUILD_TESTS=On ..
make
./bin/chatterino-test
```

### Example output

```
[==========] Running 26 tests from 8 test suites.
[----------] Global test environment set-up.
[----------] 2 tests from AccessGuardLocker
[ RUN      ] AccessGuardLocker.NonConcurrentUsage
[       OK ] AccessGuardLocker.NonConcurrentUsage (0 ms)
[ RUN      ] AccessGuardLocker.ConcurrentUsage
[       OK ] AccessGuardLocker.ConcurrentUsage (686 ms)
[----------] 2 tests from AccessGuardLocker (686 ms total)

[----------] 4 tests from NetworkCommon
[ RUN      ] NetworkCommon.parseHeaderList1
[       OK ] NetworkCommon.parseHeaderList1 (0 ms)
[ RUN      ] NetworkCommon.parseHeaderListTrimmed
[       OK ] NetworkCommon.parseHeaderListTrimmed (0 ms)
[ RUN      ] NetworkCommon.parseHeaderListColonInValue
...
[ RUN      ] TwitchAccount.NotEnoughForMoreThanOneBatch
[       OK ] TwitchAccount.NotEnoughForMoreThanOneBatch (0 ms)
[ RUN      ] TwitchAccount.BatchThreeParts
[       OK ] TwitchAccount.BatchThreeParts (0 ms)
[----------] 3 tests from TwitchAccount (2 ms total)

[----------] Global test environment tear-down
[==========] 26 tests from 8 test suites ran. (10297 ms total)
[  PASSED  ] 26 tests.
```

## Adding your own benchmark

1. Create a new file for the file you're adding benchmark for. If you're creating benchmarks for `src/providers/emoji/Emojis.cpp`, create `benchmarks/src/Emojis.cpp`.
2. Add the newly created file to `benchmarks/CMakeLists.txt` in the `benchmark_SOURCES` variable (see the comment near it)

See `benchmarks/src/Emojis.cpp` for simple benchmark you can base your benchmarks off of.

## Building and running benchmarks

```sh
mkdir build-benchmarks
cd build-benchmarks
cmake -DBUILD_BENCHMARKS=On ..
make
./bin/chatterino-benchmark
```

### Example output

```
2021-07-18T13:12:11+02:00
Running ./bin/chatterino-benchmark
Run on (12 X 4000 MHz CPU s)
CPU Caches:
  L1 Data 32 KiB (x6)
  L1 Instruction 32 KiB (x6)
  L2 Unified 256 KiB (x6)
  L3 Unified 15360 KiB (x1)
Load Average: 2.86, 3.08, 3.51
***WARNING*** CPU scaling is enabled, the benchmark real time measurements may be noisy and will incur extra overhead.
--------------------------------------------------------------
Benchmark                    Time             CPU   Iterations
--------------------------------------------------------------
BM_ShortcodeParsing       2394 ns         2389 ns       278933
```
