#pragma once
#ifndef ENGINE_SHARED_ENGINE_H
#define ENGINE_SHARED_ENGINE_H

#include "types/app.h"

AsyncHandler  engine_async_handler(void);
ChangeHandler engine_change_handler(void);

#endif
