#ifndef MENU_VIDEO_H
#define MENU_VIDEO_H

#include "game/gui/component.h"
#include "game/protos/scene.h"

component *menu_video_create(scene *s);
component *menu_hd_create(scene *s); // OpenGL3-HD options: HD art, widescreen

#endif // MENU_VIDEO_H
