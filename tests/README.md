To run tests, you'll first need to enable the test flag in cmake. You can do this by adding the `-DBUILD_TESTS=On` flag to your cmake setup call. (e.g. `mkdir build && cd build && cmake -DBUILD_TESTS=On ..`)

After building MuggyRino and starting the fixtures below, run `ctest --test-dir build --output-on-failure` from the repository root. Use the directory you configured if it differs from `build`. Set `QT_QPA_PLATFORM=minimal` for a headless run that includes the paste test with its own clipboard.

# Pre-requisites to running tests

- Download [httpbox v0.2.1](https://github.com/Chatterino/httpbox/releases/tag/v0.2.1) for your platform and run `httpbox --host 127.0.0.1 --port 9051`.

- Download [twitch-pubsub-server-test v1.0.12](https://github.com/Chatterino/twitch-pubsub-server-test/releases/tag/v1.0.12) for your platform. In the extracted directory, run `./server 127.0.0.1:9050 127.0.0.1:9052` (`server.exe` on Windows). The suite uses both WebSocket ports.

You can also start the fixtures with `docker compose -f tests/docker-compose.yml up` from the repository root.

# Modifying message building

If you make a change that has to do with message building, there's a big chance that some of the snapshot tests will fail.
If this happens, you might want to:

1. Set the `UPDATE_SNAPSHOTS` boolean at the top of the [IrcMessageHandler.cpp](./src/IrcMessageHandler.cpp) test file to `true`
1. Re-run the tests (this will update the snapshots to match your new reality)
1. Reset `UPDATE_SNAPSHOTS` to `false` again
1. Then run the tests a final time.

Once this is done, you should take a look at the changes made to the snapshot json files to ensure that it looks correct.
