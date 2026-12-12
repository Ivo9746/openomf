# Included by the test runner scripts: turns off every SDL controller backend that reads real hardware, so that a
# gamepad plugged into the test machine cannot influence a test. SDL reads its hints from the environment.
set(ENV{SDL_JOYSTICK_HIDAPI} "0")
set(ENV{SDL_JOYSTICK_RAWINPUT} "0")
set(ENV{SDL_JOYSTICK_WGI} "0")
set(ENV{SDL_DIRECTINPUT_ENABLED} "0")
set(ENV{SDL_XINPUT_ENABLED} "0")
