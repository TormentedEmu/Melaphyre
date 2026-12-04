/* Melaphyre configuration of the Lua library (Docs/Design/Scripting.md section 2.2). Forced into
   every Lua source file (/FI on MSVC, -include on GCC and Clang); no vendored file is edited. */
#pragma once

/* Fixed string-hash seed: pairs() over string keys iterates in the same order on every run, so a
   scene played twice behaves the same. Lua's default seed mixes time(NULL) and ASLR addresses. */
#define luai_makeseed(L) 0x4D454C41u

/* Portable strftime subset (ISO C89 conversions): os.date accepts the same formats on every OS
   (Windows otherwise accepts %z and '#' flags, POSIX accepts %e, %F, %E*, %O*). */
#define LUA_STRFTIMEOPTIONS "aAbBcdHIjmMpSUwWxXyYZ%"
