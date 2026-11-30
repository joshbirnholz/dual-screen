// SPDX-License-Identifier: GPL-3.0-or-later
#include "module_api.h"
const dswp_api *dswp_get_api(uint32_t abi) {
    static const dswp_api api = { DSWP_MODULE_ABI, sizeof(dswp_api),
        wupstream_open_mode, wupstream_frame, wupstream_audio,
        wupstream_input, wupstream_mic, wupstream_rumble, wupstream_close, wupstream_brightness, wupstream_camera, wupstream_nfc, wupstream_nfc_write };
    return abi == DSWP_MODULE_ABI ? &api : 0;
}
