#ifndef ORIGINS_SHADER_BUILD_H
#define ORIGINS_SHADER_BUILD_H
/* --build-shaders: the games' programs into the shader cache, and once none is missing there, into the driver's. 0 when
 * done, ORIGINS_SHADERS_AGAIN to be run once more. */
#define ORIGINS_SHADERS_AGAIN 3
int origins_build_shaders(const char* vfs_root, const char* elf_dir);
/* At a game's start, before its window: that in a process of its own, if it has not been done for this executable and
 * driver. ORIGINS_SHADER_BUILD=0: not. */
void origins_shaders_ready(void);
#endif
