#include "comm.h"
#include "nc2000.h"
#include <cstring>
#include <iostream>
#include <map>
#include "sound.h"
#include "misc/udp_server.h"
#include "key_new.h"
#include "settings.h"
#include "display.h"
#include "console.h"
#include "lcdstripe/lcdpainter.h"
#include "rtc.h"
#include "headless.h"

using namespace std;

SDL_Window* window;
SDL_Renderer* renderer;
MyLCDView*  lcdview;

static string resolve_resource_path(const string &rel) {
  if (fileExists(rel)) return rel;
  char *base = SDL_GetBasePath();
  if (base) {
    string candidate = string(base) + rel;
    SDL_free(base);
    if (fileExists(candidate)) return candidate;
  }
  return rel;
}

//Initialize Resource, this function is not supposed to be called repeatedly, otherwise there will be resource leak.
// If you are trying to create an emscripten/android/ios version, init_resource() should be called only once,
// emu_entry() is the only function you need to re-call after switching rom or model. 
void init_resource() {
  //render_driver defaults to "opengl" on windows, empty on other platforms.
  //an empty value (e.g. --sdl-hint-render-driver "") means don't set the hint at all.
  if(!render_driver.empty()) {
    if(debug_level>=1) printf("SDL_HINT_RENDER_DRIVER=%s\n", render_driver.c_str());
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, render_driver.c_str());
  }
  int res1=SDL_SetThreadPriority(SDL_THREAD_PRIORITY_TIME_CRITICAL);
  if(debug_level>=1) printf("SDL_SetThreadPriority returned %d\n", res1);

  if(listen_port>0) init_udp_server(listen_port);

  lcd_effect_buffer = (unsigned char*)new int[SCREEN_HEIGHT*total_size* SCREEN_WIDTH*total_size];
  memset(lcd_effect_buffer, 0, SCREEN_HEIGHT*total_size* SCREEN_WIDTH*total_size * 4);

  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) < 0) {
    std::cout << " Failed to initialize SDL : " << SDL_GetError() << std::endl;
    exit(-1);
  }
  init_audio();

  int base_w = (SCREEN_WIDTH + LEFT_GAP + RIGHT_GAP - 1) * total_size + LEFT_GAP_EXTRA + RIGHT_GAP_EXTRA + LCD_BORDER * 2;
  int base_h = SCREEN_HEIGHT * total_size + LCD_BORDER * 2;
  Uint32 win_flags = allow_resize ? SDL_WINDOW_RESIZABLE : 0;
#ifdef __APPLE__
  win_flags |= SDL_WINDOW_ALLOW_HIGHDPI;
#endif
  window =
    SDL_CreateWindow(get_str_of_mode().c_str(), 0, 40, base_w * lcd_scale, base_h * lcd_scale, win_flags);
  if (!window) {
    std::cout << "Failed to create window : " << SDL_GetError() << std::endl;
    exit(-1);
  }
  SDL_StopTextInput();
  renderer = SDL_CreateRenderer(window, -1, 0);
  if (!renderer) {
    std::cout << "Failed to create renderer : " << SDL_GetError() << std::endl;
    exit(-1);
  }
  SDL_RenderSetLogicalSize(renderer, base_w, base_h);
  lcd_texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR32,
    SDL_TEXTUREACCESS_STREAMING, SCREEN_WIDTH * total_size, SCREEN_HEIGHT * total_size);
  if (!lcd_texture) {
    std::cout << "Failed to create lcd texture : " << SDL_GetError() << std::endl;
    exit(-1);
  }
  SDL_SetTextureBlendMode(lcd_texture, SDL_BLENDMODE_NONE);

  string json_path = resolve_resource_path("resource/lcdstripe_slice_" + lcdstripe_suffix + ".json");
  string bmp_path = resolve_resource_path("resource/lcdstripe_" + lcdstripe_suffix + ".bmp");
  lcdview = new MyLCDView(json_path.c_str());
  lcdview->loadStripeTexture(bmp_path.c_str(), renderer);
  
}

long long get_real_time_ms() {
    struct timespec spec;
    if (clock_gettime(CLOCK_REALTIME, &spec) == -1) {
        // Handle error, e.g., print an error message and exit
        perror("clock_gettime");
        return -1; 
    }
    // Convert seconds and nanoseconds to milliseconds
    return (long long)spec.tv_sec * 1000 + (long long)spec.tv_nsec / 1000000; 
}

void delay_milliseconds(int ms){
  if(spin_wait){
    u64_t start_tick = SDL_GetTicks64();
    while(SDL_GetTicks64() < start_tick + ms) {
        spin_iterations(100*1000);
    }
  }
  else {
    SDL_Delay(ms);
  }
}
void main_loop() {
  bool loop = true;
  bool power_save= false;

  u64_t start_tick = SDL_GetTicks64();
  u64_t expected_tick = 0;

  u64_t last_key_pressed_tick = start_tick;


  i64_t last_time_rtc=0;
  i64_t current_time_rtc=0;


  while (loop) {
    if(sync_on_resume && enable_auto_time_sync)
    {
      last_time_rtc = current_time_rtc;
      current_time_rtc = get_real_time_ms();
      if(last_time_rtc && last_time_rtc > current_time_rtc) {
        if(debug_level>=1) printf("oops, time goes back, last=%lld current=%lld, delta=%lld\n",last_time_rtc,current_time_rtc, current_time_rtc - last_time_rtc);
      }
      if(last_time_rtc && llabs(current_time_rtc - last_time_rtc) > 10*1000) {
        if(debug_level>=1) printf("detected time jump last=%lld current=%lld, delta=%lld\n",last_time_rtc,current_time_rtc,current_time_rtc-last_time_rtc);
        //there is timejump in between, likely because of system sleep and recover
        if(nc2000mode||nc3000mode){
            sync_time_2000();
        }
        if(nc1020mode){
            sync_time_1020();
        }
      }
    }

    if(power_save) {
      delay_milliseconds(200);
    }
    if(! power_save){
      RunTimeSlice(SLICE_INTERVAL);
    }
  
    if(reload_pending){
      if(debug_level>=1) printf("reload pending, exit main loop\n");
      break;
    }

    SDL_Event event;
    bool key_pressed= false;
    
    while (SDL_PollEvent(&event)) {
      if ( event.type == SDL_QUIT ) {
        loop = false;
      } else if (event.type == SDL_KEYDOWN || event.type == SDL_KEYUP) {
        key_pressed = true;
        bool key_down = (event.type == SDL_KEYDOWN);
        if(event.key.keysym.sym==SDLK_LSHIFT || event.key.keysym.sym==SDLK_RSHIFT){
          shift_down=key_down;
          continue;
        }
        if(event.key.keysym.sym==SDLK_LCTRL || event.key.keysym.sym==SDLK_RCTRL){
          ctrl_down=key_down;
          continue;
        }
        bool console_on_saved=console_on;
        handle_console(event.key.keysym.sym, key_down);// handles 1. console toggle 2. console itself
        if(console_on_saved){
          continue;
        }
        handle_key_wayback(event.key.keysym.sym,key_down);
      } else if (event.type == SDL_TEXTINPUT) {
        input_text(event.text.text);
      } else if (event.type == SDL_MOUSEBUTTONDOWN) {
        key_pressed = true;
      } else if (event.type == SDL_WINDOWEVENT &&
                 (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                  event.window.event == SDL_WINDOWEVENT_MOVED ||
                  event.window.event == SDL_WINDOWEVENT_RESTORED)) {
        key_pressed = true;
      }
    }

    if(!power_save){
      Render(expected_tick);
    }
    u64_t current_time = SDL_GetTicks64();

    if (key_pressed) {
      last_key_pressed_tick = current_time;
    }

    if(current_time - last_key_pressed_tick >power_save_interval*1000ll){
      if(power_save == false){
        power_save = true;
        printf("enter power save\n");
      }
    }else{
      if(power_save == true) {
        power_save = false;
        if(enable_auto_time_sync&&sync_on_resume){
          if(nc2000mode||nc3000mode){
            printf("sync time on power save resume\n");
            sync_time_2000();
          }
          if(nc1020mode){
            printf("sync time on power save resume\n");
            sync_time_1020();
          }
        }
      }
    }

    expected_tick+=SLICE_INTERVAL;
    u64_t actual_tick= current_time - start_tick;

    if(fast_forward && !fast_forward_limit) {
        expected_tick =actual_tick;
    }

    //if actual is behind expected_tick too much, we only remember 300ms
    if(actual_tick >expected_tick + 300) {
      expected_tick = actual_tick-300;
    }

    // similiar strategy as above
    if(expected_tick > actual_tick + 300) {
      actual_tick = expected_tick-300;
    }

    if(actual_tick < expected_tick) {
      delay_milliseconds(expected_tick-actual_tick);
      long long exceed=SDL_GetTicks64() -start_tick  -expected_tick;
      if(exceed>10){
        if(debug_level>=1) printf("oops sleep too much %lld\n",exceed);
      }
    }

  }
}

//Entry Point of the emulator, this function can be called repeatedly if you need.
// repeating calling this function can be useful if you are creating an emscripten/android/ios version.
//E.g., you can change model and rom path, then call this function again to switch to new model and rom without restarting the whole program,
// check reload/load_nc2000/load_nc1020 command in cmd.cpp as an example
void emu_entry(){ 
    LoadNC2k();
    main_loop();
}

int main(int argc, char* args[]) {
  process_args(argc, args);
  if (headless_mode) {
    headless_main();
    return 0;
  }
  init_resource();

  do {
    reload_pending=false;
    emu_entry();
  } while (reload_pending);

  SaveNC2kIfNeed(); // handle --auto-save-flash or --auto-save-all

  shutdown_audio(); //explictly shutdown audio to avoid bug on some platform. Other resources doesn't need this, since OS can always recollect them correctly.
  SDL_Quit();

  return 0;
}
