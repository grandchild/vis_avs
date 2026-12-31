/*
  LICENSE
  -------
Copyright 2005 Nullsoft, Inc.
All rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

  * Redistributions of source code must retain the above copyright notice,
    this list of conditions and the following disclaimer.

  * Redistributions in binary form must reproduce the above copyright notice,
    this list of conditions and the following disclaimer in the documentation
    and/or other materials provided with the distribution.

  * Neither the name of Nullsoft nor the names of its contributors may be used to
    endorse or promote products derived from this software without specific prior
    written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL
THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT
OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

*/
#ifndef _R_DEFS_H_
#define _R_DEFS_H_

#include "matrix.h"

#include "../platform.h"

#include <string.h>  // Many if not all components need strcpy or memcpy.

#define M_PI 3.14159265358979323846
#define NBUF 8

// 64k is the maximum component size in AVS
#define MAX_CODE_LEN         (1 << 16)
// 1 drive letter + 1 colon + 1 backslash + 256 path + 1 terminating null
#define MAX_PATH             260
// Same as MAX_PATH now, but while MAX_PATH could be anything, LEGACY_SAVE_PATH_LEN is
// fixed as part of the legacy preset file format.
#define LEGACY_SAVE_PATH_LEN 260
// Maximum number of threads
#define MAX_SMP_THREADS      8
// Length of the APE ID string which includes trailing null-bytes if any
#define LEGACY_APE_ID_LENGTH 32

#ifndef RGB
#define RGB(r, g, b) ((((r) & 0xff) << 16) | (((g) & 0xff) << 8) | ((b) & 0xff))
#endif

/**
 * struct line_blend_mode {
 *     uint8_t blendmode;         // 0 - 9
 *     uint8_t adjustable_value;  // 0 - 255
 *     uint8_t linesize;          // 0 - 255
 *     // (_special & 0x80) != 0 ? pre-render call on transition, skip rendering.
 *     // Within SetRenderMode, bit 32 is used to signal effect disabled (if set!)
 *     uint8_t _special;
 * }
 */
extern int g_line_blend_mode;

void doAVSEvalHighLight(void* hwndDlg, unsigned int sub, char* data);

#endif
