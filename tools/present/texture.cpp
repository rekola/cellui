// Trial 6 control. Measure an SDL texture upload and draw submission in isolation.
// No swap: SDL_RenderPresent would require presenting from the main thread.
#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <format>
#include <iostream>
#include <cstdlib>
#include <vector>

int main() {
  if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
  for (int w : {900,1917}) {
    int h = w == 900 ? 576 : 1008;
    SDL_Window *window = nullptr;
    SDL_Renderer *renderer = nullptr;
    if (!SDL_CreateWindowAndRenderer("Texture control",w,h,0,&window,&renderer)) return 1;
    auto texture = SDL_CreateTexture(renderer,SDL_PIXELFORMAT_XRGB8888,SDL_TEXTUREACCESS_STREAMING,w,h);
    if (!texture) return 1;
    std::vector<Uint32> pixels(size_t(w)*size_t(h));
    for (int divisor : {1,2}) {
      SDL_Rect rect{0,0,w/divisor,h/divisor};
      std::vector<double> samples;
      for (int i=0; i<1000; ++i) {
        SDL_PumpEvents();
        std::fill(pixels.begin(),pixels.end(),Uint32(i));
        auto start = std::chrono::steady_clock::now();
        if (!SDL_UpdateTexture(texture,&rect,pixels.data(),4*w) ||
            !SDL_RenderTexture(renderer,texture,nullptr,nullptr) || !SDL_FlushRenderer(renderer)) return 1;
        samples.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
      }
      std::sort(samples.begin(),samples.end());
      std::cout << std::format("{} {}x{} update {}x{} submit_ms median={:.4f} p99={:.4f}\n",
             SDL_GetRendererName(renderer),w,h,rect.w,rect.h,samples[499],samples[989]);
    }
    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
  }
  SDL_Quit();
}
