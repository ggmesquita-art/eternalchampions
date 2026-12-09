// Entrada unificada: teclado, SDL_Gamepad (hotplug) e mouse -> acoes.
#pragma once
#include "render.h"
#include <vector>

enum Action { A_UP, A_DOWN, A_LEFT, A_RIGHT, A_ACCEPT, A_BACK, A_TABPREV, A_TABNEXT, A_HELP, A_RESET, A_START, A_SELECT, A_COUNT };

struct Capture {          // primeira entrada fisica nova neste frame (so quando capture_enabled)
    int kind = 0;           // 0 nada, 1 tecla, 2 botao do controle, 3 eixo
    int code = 0;           // scancode / SDL_GAMEPAD_BUTTON_* / SDL_GAMEPAD_AXIS_*
    int dir = 0;            // eixo: -1/+1
};

struct InputState {
    bool pressed[A_COUNT] = {};   // disparo neste frame (inclui repeticao ao segurar p/ direcionais e abas)
    bool held[A_COUNT] = {};
    // mouse (coordenadas do canvas)
    float mouse_x = -1, mouse_y = -1;
    bool mouse_inside = false;
    bool mouse_moved = false;     // moveu neste frame (hover so troca foco quando move)
    bool mouse_click = false;     // botao esquerdo solto/pressionado neste frame
    bool mouse_right_click = false;
    int wheel = 0;                // +1 = para cima
    bool quit = false;
    bool any_input = false;       // qualquer tecla/botao/clique neste frame
    bool using_pad = false;       // ultimo dispositivo usado foi controle
    Capture cap;                  // captura de bind
    std::string text;             // SDL_EVENT_TEXT_INPUT deste frame (so com text_input ligado)
    bool new_key[SDL_SCANCODE_COUNT] = {};   // tecla apertada neste frame (borda)
    bool ctrl = false, shift = false;
    bool p(Action a) const { return pressed[a]; }
};

class Input {
public:
    void init(SDL_Window* win = nullptr);
    void shutdown();
    // Chamar uma vez por frame: processa eventos pendentes e calcula `state`. dt em segundos.
    void poll(Render& r, float dt);
    const InputState& state() const { return st_; }
    int pad_count() const { return (int)pads_.size(); }
    const char* pad_name(int i) const;
    void inject(Action a) { inject_[a] = true; }   // uso interno/teste
    SDL_Gamepad* pad(int i) const { return i >= 0 && i < (int)pads_.size() ? pads_[i] : nullptr; }
    int pad_family(int i) const;                    // 0 Xbox/generico, 1 PlayStation, 2 Nintendo
    bool text_input = false;                        // liga SDL_StartTextInput (edicao de nome)
    void set_text_input(bool on);
    bool capture_enabled = false;                   // ligar so durante a captura de bind

private:
    void open_pad(SDL_JoystickID id);
    void close_pad(SDL_JoystickID id);
    SDL_Window* window_ = nullptr;
    std::vector<SDL_Gamepad*> pads_;
    InputState st_;
    bool inject_[A_COUNT] = {};
    float hold_t_[A_COUNT] = {};
    bool prev_held_[A_COUNT] = {};
    bool last_pad_ = false;
    unsigned char prev_keys_[SDL_SCANCODE_COUNT] = {};
    unsigned char prev_btn_[8][SDL_GAMEPAD_BUTTON_COUNT] = {};
    signed char prev_axis_[8][SDL_GAMEPAD_AXIS_COUNT] = {};
};
