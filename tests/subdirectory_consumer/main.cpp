#include "luil/text/fonts.h"

#include <windows.h>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    return luil::load_codicon_typeface() == nullptr ? 1 : 0;
}
