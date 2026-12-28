#include "ps2_mouse_protocol.h"

#define SCENE_PS2_MOUSE_SET_DEFAULTS 0xf6U
#define SCENE_PS2_MOUSE_SET_RATE 0xf3U
#define SCENE_PS2_MOUSE_GET_ID 0xf2U
#define SCENE_PS2_MOUSE_PACKET_TAG (1U << 3U)
#define SCENE_PS2_MOUSE_X_SIGN (1U << 4U)
#define SCENE_PS2_MOUSE_Y_SIGN (1U << 5U)
#define SCENE_PS2_MOUSE_OVERFLOW ((1U << 6U) | (1U << 7U))

static bool identify(const struct scene_ps2_mouse_transport *transport, uint8_t *id) {
    return transport->command(transport->context, SCENE_PS2_MOUSE_GET_ID) &&
        transport->read(transport->context, id);
}

static bool select_mode(const struct scene_ps2_mouse_transport *transport,
        uint8_t middle_rate, uint8_t *id) {
    const uint8_t rates[] = {200U, middle_rate, 80U};
    for (size_t i = 0; i < sizeof(rates); ++i) {
        if (!transport->command(transport->context, SCENE_PS2_MOUSE_SET_RATE) ||
            !transport->command(transport->context, rates[i])) {
            return false;
        }
    }
    return identify(transport, id);
}

static bool valid_id(uint8_t id) {
    return id == SCENE_PS2_MOUSE_ID_BASIC || id == SCENE_PS2_MOUSE_ID_WHEEL ||
        id == SCENE_PS2_MOUSE_ID_EXPLORER;
}

bool scene_ps2_mouse_negotiate(
    const struct scene_ps2_mouse_transport *transport,
    uint8_t requested_id,
    uint8_t *device_id
) {
    if (transport == 0 || transport->command == 0 || transport->read == 0 ||
        device_id == 0 || !valid_id(requested_id) ||
        !transport->command(transport->context, SCENE_PS2_MOUSE_SET_DEFAULTS)) {
        return false;
    }
    /* Defaults do not necessarily reset the active wire protocol. Only the
     * last acknowledged query determines how many bytes we will consume. */
    uint8_t id;
    if (requested_id == SCENE_PS2_MOUSE_ID_BASIC) {
        if (!identify(transport, &id) || id != SCENE_PS2_MOUSE_ID_BASIC) {
            return false;
        }
    } else {
        if (!select_mode(transport, 100U, &id)) {
            return false;
        }
        if (id == SCENE_PS2_MOUSE_ID_WHEEL && requested_id == SCENE_PS2_MOUSE_ID_EXPLORER &&
            !select_mode(transport, 200U, &id)) {
            return false;
        }
        if (!valid_id(id) || id > requested_id) {
            return false;
        }
    }
    *device_id = id;
    return true;
}

bool scene_ps2_mouse_decoder_init(
    struct scene_ps2_mouse_decoder *decoder, uint8_t device_id
) {
    if (decoder == 0 || !valid_id(device_id)) {
        return false;
    }
    *decoder = (struct scene_ps2_mouse_decoder){
        .length = device_id == SCENE_PS2_MOUSE_ID_BASIC ? 3U : 4U,
        .device_id = device_id
    };
    return true;
}

static int32_t signed_field(uint8_t value, unsigned bits) {
    const int32_t range = 1 << bits;
    const int32_t field = value & (range - 1);
    return field >= range / 2 ? field - range : field;
}

bool scene_ps2_mouse_decode(
    struct scene_ps2_mouse_decoder *decoder,
    uint8_t value,
    struct scene_pointer_event *event
) {
    if (decoder == 0 || event == 0 ||
        (decoder->length != 3U && decoder->length != 4U) ||
        decoder->index >= decoder->length) {
        return false;
    }
    if (decoder->index == 0 && (value & SCENE_PS2_MOUSE_PACKET_TAG) == 0) {
        return false;
    }
    decoder->packet[decoder->index++] = value;
    if (decoder->index != decoder->length) {
        return false;
    }
    decoder->index = 0;
    const uint8_t flags = decoder->packet[0];
    if ((flags & SCENE_PS2_MOUSE_OVERFLOW) != 0) {
        return false;
    }
    uint8_t buttons = flags & (
        SCENE_POINTER_BUTTON_LEFT | SCENE_POINTER_BUTTON_RIGHT |
        SCENE_POINTER_BUTTON_MIDDLE
    );
    /* The header supplies the ninth bit of each X/Y displacement. */
    const int32_t x = (int32_t)decoder->packet[1] -
        ((flags & SCENE_PS2_MOUSE_X_SIGN) != 0 ? 256 : 0);
    const int32_t y = (int32_t)decoder->packet[2] -
        ((flags & SCENE_PS2_MOUSE_Y_SIGN) != 0 ? 256 : 0);
    int32_t wheel = 0;
    int32_t horizontal = 0;
    const uint8_t extra = decoder->packet[3];
    if (decoder->device_id == SCENE_PS2_MOUSE_ID_WHEEL) {
        wheel = -signed_field(extra, 8);
    } else if (decoder->device_id == SCENE_PS2_MOUSE_ID_EXPLORER) {
        const uint8_t tag = extra & 0xc0U;
        if (tag == 0) {
            wheel = -signed_field(extra, 4);
            buttons |= (extra & 0x30U) >> 1U;
        } else if (tag == 0x40U || tag == 0x80U) {
            /* A tagged scroll carries no side-button snapshot. */
            buttons |= decoder->buttons & (SCENE_POINTER_BUTTON_SIDE | SCENE_POINTER_BUTTON_EXTRA);
            if (tag == 0x40U) {
                horizontal = -signed_field(extra, 6);
            } else {
                wheel = -signed_field(extra, 6);
            }
        } else {
            return false;
        }
    }
    *event = (struct scene_pointer_event){
        .delta_x = x,
        .delta_y = -y,
        .wheel_delta = wheel,
        .horizontal_delta = horizontal,
        .buttons = buttons,
        .changed_buttons = buttons ^ decoder->buttons
    };
    decoder->buttons = buttons;
    return true;
}
