#pragma once
#ifndef ENGINE_INTERNAL_H
#define ENGINE_INTERNAL_H

#include "app.h"

// Handler registrado via engine_set_async_handler (NULL se ninguém registrou).
AsyncHandler engine_async_handler(void);

#if defined(_WIN32)
void windows_runner(App *app);

typedef struct AsyncScheduler AsyncScheduler;

// Copia as tasks e passa a agendá-las numa thread própria.
// Retorna NULL se não há nada para rodar.
AsyncScheduler *async_scheduler_start(const AsyncFunc *tasks, size_t len, AsyncHandler handler);

// Para de disparar novas execuções. Não espera as que já estão rodando:
// elas terminam sozinhas e liberam o que usam.
void async_scheduler_stop(AsyncScheduler *s);
#endif

#endif
