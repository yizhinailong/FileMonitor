#include <SDL3/SDL_main.h>

import file_monitor.gui;

int main(int /*argc*/, char* /*argv*/[])
{
    file_monitor::gui::Application application;
    return application.Run();
}
