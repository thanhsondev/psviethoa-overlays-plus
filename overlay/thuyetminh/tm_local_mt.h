// OPUS-MT English -> Vietnamese, one in-process CPU worker.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "tm_service.h"
#include <string>

bool tm_mt_translate(const std::string& src, std::string& text, std::string& error);
bool tm_mt_loaded();
bool tm_mt_loading();
void tm_mt_preload();
void tm_mt_keep_warm();   // call often while there is nothing to translate
void tm_mt_release();
void tm_mt_set_model_path(const char* path);
bool tm_mt_load_failed();
bool tm_mt_model_exists();
std::string tm_mt_status();
#define TM_MT_MODEL_PATH TM_ROOT "/models/mt/opus-en-vi.bin"
