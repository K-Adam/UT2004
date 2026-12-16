#include "SDLLaunchPrivate.h"
#include "SDLLaunchContent.h"

// Phones have one window, so SDLDrv takes this one over and the logo stays up until the game draws.
// It gets the GL ES 3 context OpenGLDrv asks for, so the window's EGL config suits that one too.
void InitSplash(const TCHAR *filename)
{
    // SDL takes a relative path on Android as one in the app's internal storage, not the working folder.
    TArray<BYTE> Data;
    SDL_Surface *image = filename && appLoadFileToArray(Data, filename) ? SDL_LoadSurface_IO(SDL_IOFromConstMem(Data.GetData(), Data.Num()), true) : NULL;
    if (image == NULL || !SDL_Init(SDL_INIT_VIDEO))
    {
        SDL_DestroySurface(image);
        return;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    // SDLDrv destroys the renderer when it adopts the window.
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    if (SDL_CreateWindowAndRenderer("UT2004", 0, 0, SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN | MobileWindowFlags, &window, &renderer))
    {
        SDL_Texture *texture = SDL_CreateTextureFromSurface(renderer, image);
        int w, h;
        SDL_GetCurrentRenderOutputSize(renderer, &w, &h);
        float scale = SDL_min(0.6f * w / image->w, 0.6f * h / image->h);
        SDL_FRect dest = { (w - image->w * scale) / 2, (h - image->h * scale) / 2, image->w * scale, image->h * scale };
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        SDL_RenderTexture(renderer, texture, NULL, &dest);
        SDL_RenderPresent(renderer);
        SDL_DestroyTexture(texture);
    }
    SDL_DestroySurface(image);
}
