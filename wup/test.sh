#!/bin/sh
set -eu
cd "$(dirname "$0")"
mkdir -p build/tests
${CC:-cc} -std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    probe/reassembly.c tests/reassembly_test.c -o build/tests/reassembly-test
build/tests/reassembly-test

${CC:-cc} -std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    tests/video_submit_test.c -o build/tests/video-submit-test
build/tests/video-submit-test

${CC:-cc} -std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    tests/decoder_guard_test.c -o build/tests/decoder-guard-test
build/tests/decoder-guard-test

${CC:-cc} -std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    tests/refresh_clock_test.c -lm -o build/tests/refresh-clock-test
build/tests/refresh-clock-test

${CC:-cc} -std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    probe/audio_buffer.c tests/audio_buffer_test.c -o build/tests/audio-buffer-test
build/tests/audio-buffer-test

${CC:-cc} -std=c11 -g -Wall -Wextra -Werror \
    tests/media_priority_test.c -lpthread -o build/tests/media-priority-test
build/tests/media-priority-test


${CC:-cc} -std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    tests/menu_state_test.c -o build/tests/menu-state-test
build/tests/menu-state-test

${CC:-cc} -std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    host/menu_render.c tests/menu_render_test.c host/fonts.c -o build/tests/menu-render-test
build/tests/menu-render-test

${CC:-cc} -std=c11 -g -Wall -Wextra -Werror \
    tests/control_driver.c -lz -o build/tests/control-driver
build/tests/control-driver --scratch-test
build/tests/control-driver --tv-test

${CC:-cc} -std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    tests/eeprom_protocol_test.c -o build/tests/eeprom-protocol-test
build/tests/eeprom-protocol-test

${CC:-cc} -std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I tests/motion_sdk_stubs companion/motion_factory.c tests/motion_factory_test.c -o build/tests/motion-factory-test
build/tests/motion-factory-test

${CC:-cc} -std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I tests/motion_sdk_stubs -DDSWC_MOTION_RECORD_PATH='"build/tests/motion-record.csv"' \
    companion/motion_record.c tests/motion_record_test.c -o build/tests/motion-record-test
build/tests/motion-record-test

${CC:-cc} -std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    tests/companion_data_test.c -lz -o build/tests/companion-data-test
build/tests/companion-data-test

${CXX:-c++} -std=c++17 -g -Wall -Wextra -Werror \
    tests/mic_pipe_test.cpp -lpthread -o build/tests/mic-pipe-test
build/tests/mic-pipe-test
python3 tests/mic_helper_test.py

# Native update installer tests use the host's SHA-256 implementation.
task_update_crypto=
if [ "$(uname -s)" != Darwin ]; then task_update_crypto=-lcrypto; fi
${CC:-cc} -std=c11 -g -Wall -Wextra -Werror -Wno-deprecated-declarations \
    -fsanitize=address,undefined -fno-sanitize-recover=all -I tests/update_sdk_stubs \
    tests/update_test.c $task_update_crypto -lpthread -o build/tests/update-test
build/tests/update-test

for task_camera_test in camera_stream camera_capture; do
    ${CC:-cc} -std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
        tests/${task_camera_test}_test.c -o build/tests/${task_camera_test}-test
    build/tests/${task_camera_test}-test
done

${CC:-cc} -std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    tests/nfc_test.c -lpthread -o build/tests/nfc-test
build/tests/nfc-test

${CC:-cc} -std=c11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    tests/nfc_write_test.c -lpthread -o build/tests/nfc-write-test
build/tests/nfc-write-test
