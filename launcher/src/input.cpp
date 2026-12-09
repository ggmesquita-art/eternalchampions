#include "input.h"
#include <cmath>
#include <cstring>

void Input::init(SDL_Window* win) {
    window_ = win;
    SDL_SetGamepadEventsEnabled(true);
    int n = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&n);
    if (ids) {
        for (int i = 0; i < n; ++i) open_pad(ids[i]);
        SDL_free(ids);
    }
}

void Input::shutdown() {
    for (auto* p : pads_) SDL_CloseGamepad(p);
    pads_.clear();
}

void Input::open_pad(SDL_JoystickID id) {
    if (!id || !SDL_IsGamepad(id)) return;
    for (auto* p : pads_) if (SDL_GetGamepadID(p) == id) return;
    SDL_Gamepad* c = SDL_OpenGamepad(id);
    if (c) pads_.push_back(c);
}

void Input::close_pad(SDL_JoystickID id) {
    for (size_t i = 0; i < pads_.size(); ++i) {
        if (SDL_GetGamepadID(pads_[i]) == id) {
            SDL_CloseGamepad(pads_[i]);
            pads_.erase(pads_.begin() + i);
            return;
        }
    }
}

const char* Input::pad_name(int i) const {
    if (i < 0 || i >= (int)pads_.size()) return "";
    const char* n = SDL_GetGamepadName(pads_[i]);
    return n ? n : "Controller";
}

void Input::poll(Render& r, float dt) {
    if (!window_) window_ = r.window;
    st_.mouse_moved = false;
    st_.mouse_click = false;
    st_.mouse_right_click = false;
    st_.wheel = 0;
    st_.any_input = false;
    st_.text.clear();
    memset(st_.new_key, 0, sizeof st_.new_key);
    bool click_now[A_COUNT] = {};   // acoes por evento discreto (ex.: botao do mouse nao usado aqui)
    (void)click_now;

    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            st_.quit = true;
            break;
        case SDL_EVENT_GAMEPAD_ADDED: open_pad(e.gdevice.which); break;
        case SDL_EVENT_GAMEPAD_REMOVED: close_pad(e.gdevice.which); break;
        case SDL_EVENT_MOUSE_MOTION: {
            st_.mouse_inside = r.window_to_canvas((int)e.motion.x, (int)e.motion.y, st_.mouse_x, st_.mouse_y);
            st_.mouse_moved = true;
            last_pad_ = false;
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            st_.mouse_inside = r.window_to_canvas((int)e.button.x, (int)e.button.y, st_.mouse_x, st_.mouse_y);
            if (st_.mouse_inside) {
                if (e.button.button == SDL_BUTTON_LEFT) st_.mouse_click = true;
                if (e.button.button == SDL_BUTTON_RIGHT) st_.mouse_right_click = true;
            }
            st_.any_input = true;
            last_pad_ = false;
            break;
        }
        case SDL_EVENT_TEXT_INPUT: if (text_input) st_.text += e.text.text; break;
        case SDL_EVENT_MOUSE_WHEEL: st_.wheel += e.wheel.y > 0 ? 1 : (e.wheel.y < 0 ? -1 : 0); break;
        case SDL_EVENT_KEY_DOWN:
            if (!e.key.repeat) { st_.any_input = true; last_pad_ = false; }
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: st_.any_input = true; last_pad_ = true; break;
        default: break;
        }
    }

    // Estado mantido (polling)
    bool held[A_COUNT] = {};
    const bool* k = SDL_GetKeyboardState(nullptr);
    auto K = [&](SDL_Scancode s) { return k[s]; };
    held[A_UP] = K(SDL_SCANCODE_UP) || K(SDL_SCANCODE_W);
    held[A_DOWN] = K(SDL_SCANCODE_DOWN) || K(SDL_SCANCODE_S);
    held[A_LEFT] = K(SDL_SCANCODE_LEFT) || K(SDL_SCANCODE_A);
    held[A_RIGHT] = K(SDL_SCANCODE_RIGHT) || K(SDL_SCANCODE_D);
    held[A_ACCEPT] = K(SDL_SCANCODE_RETURN) || K(SDL_SCANCODE_KP_ENTER) || K(SDL_SCANCODE_SPACE) || K(SDL_SCANCODE_Z);
    held[A_BACK] = K(SDL_SCANCODE_ESCAPE) || K(SDL_SCANCODE_BACKSPACE);
    held[A_TABPREV] = K(SDL_SCANCODE_Q) || K(SDL_SCANCODE_PAGEUP);
    held[A_TABNEXT] = K(SDL_SCANCODE_E) || K(SDL_SCANCODE_PAGEDOWN);
    held[A_HELP] = K(SDL_SCANCODE_F1) || K(SDL_SCANCODE_H);
    held[A_RESET] = K(SDL_SCANCODE_X) || K(SDL_SCANCODE_DELETE);
    held[A_START] = K(SDL_SCANCODE_F5);
    held[A_SELECT] = K(SDL_SCANCODE_F2);
    st_.ctrl = K(SDL_SCANCODE_LCTRL) || K(SDL_SCANCODE_RCTRL);
    st_.shift = K(SDL_SCANCODE_LSHIFT) || K(SDL_SCANCODE_RSHIFT);

    for (auto* c : pads_) {
        auto B = [&](SDL_GamepadButton b) { return SDL_GetGamepadButton(c, b); };
        auto Ax = [&](SDL_GamepadAxis a) { return SDL_GetGamepadAxis(c, a) / 32767.f; };
        float lx = Ax(SDL_GAMEPAD_AXIS_LEFTX), ly = Ax(SDL_GAMEPAD_AXIS_LEFTY);
        held[A_UP] |= B(SDL_GAMEPAD_BUTTON_DPAD_UP) || ly < -0.55f;
        held[A_DOWN] |= B(SDL_GAMEPAD_BUTTON_DPAD_DOWN) || ly > 0.55f;
        held[A_LEFT] |= B(SDL_GAMEPAD_BUTTON_DPAD_LEFT) || lx < -0.55f;
        held[A_RIGHT] |= B(SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || lx > 0.55f;
        held[A_ACCEPT] |= B(SDL_GAMEPAD_BUTTON_SOUTH);
        held[A_BACK] |= B(SDL_GAMEPAD_BUTTON_EAST);
        held[A_RESET] |= B(SDL_GAMEPAD_BUTTON_WEST);
        held[A_HELP] |= B(SDL_GAMEPAD_BUTTON_NORTH);
        held[A_TABPREV] |= B(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
        held[A_TABNEXT] |= B(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
        held[A_START] |= B(SDL_GAMEPAD_BUTTON_START);
        held[A_SELECT] |= B(SDL_GAMEPAD_BUTTON_BACK);
        if (B(SDL_GAMEPAD_BUTTON_SOUTH) || std::fabs(lx) > 0.55f || std::fabs(ly) > 0.55f) last_pad_ = true;
    }
    for (int a = 0; a < A_COUNT; ++a) if (inject_[a]) { held[a] = true; inject_[a] = false; }

    // Mouse: roda = cima/baixo
    for (int a = 0; a < A_COUNT; ++a) st_.pressed[a] = false;
    if (st_.wheel > 0) st_.pressed[A_UP] = true;
    if (st_.wheel < 0) st_.pressed[A_DOWN] = true;

    const float delay = 0.35f, rate = 0.07f;
    for (int a = 0; a < A_COUNT; ++a) {
        st_.held[a] = held[a];
        bool repeats = a <= A_RIGHT || a == A_TABPREV || a == A_TABNEXT;
        if (held[a] && !prev_held_[a]) { st_.pressed[a] = true; hold_t_[a] = 0; st_.any_input = true; }
        else if (held[a] && repeats) {
            float before = hold_t_[a];
            hold_t_[a] += dt;
            if (hold_t_[a] > delay) {
                float n0 = std::floor((before - delay) / rate), n1 = std::floor((hold_t_[a] - delay) / rate);
                if (before <= delay || n1 > n0) st_.pressed[a] = true;
            }
        }
        prev_held_[a] = held[a];
    }
    st_.using_pad = last_pad_;

    // ---- captura de bind: primeira entrada fisica nova (tecla / botao / eixo) ----
    st_.cap = Capture{};
    for (int sc = 1; sc < SDL_SCANCODE_COUNT; ++sc) {
        unsigned char now = k[sc] ? 1 : 0;
        if (capture_enabled && now && !prev_keys_[sc] && !st_.cap.kind) { st_.cap.kind = 1; st_.cap.code = sc; }
        st_.new_key[sc] = now && !prev_keys_[sc];
        prev_keys_[sc] = now;
    }
    for (size_t i = 0; i < pads_.size() && i < 8; ++i) {
        for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; ++b) {
            unsigned char now = SDL_GetGamepadButton(pads_[i], (SDL_GamepadButton)b) ? 1 : 0;
            if (capture_enabled && now && !prev_btn_[i][b] && !st_.cap.kind) { st_.cap.kind = 2; st_.cap.code = b; }
            prev_btn_[i][b] = now;
        }
        for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; ++a) {
            float v = SDL_GetGamepadAxis(pads_[i], (SDL_GamepadAxis)a) / 32767.f;
            signed char now = v > 0.6f ? 1 : (v < -0.6f ? -1 : 0);
            if (capture_enabled && now && prev_axis_[i][a] != now && !st_.cap.kind) { st_.cap.kind = 3; st_.cap.code = a; st_.cap.dir = now; }
            prev_axis_[i][a] = now;
        }
    }
}

int Input::pad_family(int i) const {
    if (i < 0 || i >= (int)pads_.size()) return 0;
    switch (SDL_GetGamepadType(pads_[i])) {
    case SDL_GAMEPAD_TYPE_PS3: case SDL_GAMEPAD_TYPE_PS4: case SDL_GAMEPAD_TYPE_PS5: return 1;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO: return 2;
    default: return 0;
    }
}

void Input::set_text_input(bool on) {
    text_input = on;
    if (!window_) return;
    if (on) SDL_StartTextInput(window_); else SDL_StopTextInput(window_);
}
