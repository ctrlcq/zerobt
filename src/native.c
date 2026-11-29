#include "native.h"
#include "zb.h"
#include "ta.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef ZB_SRC_DIR
#define ZB_SRC_DIR "src"
#endif

// the strategy compiled to .so
struct compiled {
    char dir[64];
    char so[128];
    bool done;
} compiled;

// globals arent shared between threads (they load their own copy of the .so)
_Thread_local struct native {
    void *handle;
    void (*init)(void);
    void (*update)(uint32_t i);
    char so[160];
} native;

atomic_int copies;

int compile(const char *path);
void cleanup(void);
int copy_file(const char *from, const char *to);

bool is_native(const char *path){
    const char *ext = strrchr(path, '.');
    if(!ext) return false;
    return strcmp(ext, ".c") == 0 || strcmp(ext, ".cpp") == 0 || strcmp(ext, ".cc") == 0 || strcmp(ext, ".so") == 0;
}

void run_native(struct data *d, struct account *account, const char *path){
    if(native_load_strategy(d, path) == 0) native_run_strategy(account);
    native_free_strategy();
}

int native_load_strategy(struct data *d, const char *path){
    zb_set_data(d);
    native = (struct native){0};
    if(!compiled.done && compile(path)) return -1;

    snprintf(native.so, sizeof(native.so), "%s/strategy-%d.so", compiled.dir, atomic_fetch_add(&copies, 1));
    if(copy_file(compiled.so, native.so)) return -1;

    native.handle = dlopen(native.so, RTLD_NOW | RTLD_LOCAL);
    if(!native.handle){
        fprintf(stderr, "couldnt load %s: %s\n", path, dlerror());
        return -1;
    }
    native.init = (void (*)(void))dlsym(native.handle, "init");
    native.update = (void (*)(uint32_t))dlsym(native.handle, "update");
    if(!native.update){
        fprintf(stderr, "%s has no update() function (c++: extern \"C\")\n", path);
        return -1;
    }
    return 0;
}

void native_run_strategy(struct account *account){
    // reset state in init
    struct data *d = zb_data();
    zb_init(d, account);

    if(native.init) native.init();
    for(uint32_t i = 0; i < d->length; i++){
        zb_step(i);
        native.update(i);
    }
    ta_cleanup(NULL);
}

void native_free_strategy(void){
    ta_cleanup(NULL);
    if(native.handle) dlclose(native.handle);
    if(native.so[0]) unlink(native.so);
    native = (struct native){0};
}

int compile(const char *path){
    // .c -> cc, .cpp/.cc -> c++, .so used as is

    snprintf(compiled.dir, sizeof(compiled.dir), "/tmp/zerobt-XXXXXX");
    if(!mkdtemp(compiled.dir)){
        perror("mkdtemp");
        return -1;
    }
    atexit(cleanup);
    compiled.done = true;

    const char *ext = strrchr(path, '.');
    if(strcmp(ext, ".so") == 0){
        snprintf(compiled.so, sizeof(compiled.so), "%s", path);
        return 0;
    }

    if(strchr(path, '\'')){
        fprintf(stderr, "strategy path cant contain '\n");
        return -1;
    }
    snprintf(compiled.so, sizeof(compiled.so), "%s/strategy.so", compiled.dir);

    const char *cc = strcmp(ext, ".c") == 0 ? "cc -std=gnu11" : "c++ -std=c++17";
    // bsymbolic (strategys own names win so a global called close doesnt resolve to libc's close fn)
    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "%s -O2 -fPIC -shared -Wl,-Bsymbolic -I'%s' '%s' -o '%s'", cc, ZB_SRC_DIR, path, compiled.so);
    if(system(cmd) != 0){
        fprintf(stderr, "couldnt compile %s\n", path);
        return -1;
    }
    return 0;
}

void cleanup(void){
    if(!compiled.dir[0]) return;
    if(strncmp(compiled.so, compiled.dir, strlen(compiled.dir)) == 0) unlink(compiled.so);
    rmdir(compiled.dir);
}

int copy_file(const char *from, const char *to){
    FILE *in = fopen(from, "rb");
    FILE *out = in ? fopen(to, "wb") : NULL;
    if(!in || !out){
        fprintf(stderr, "couldnt copy %s\n", from);
        if(in) fclose(in);
        return -1;
    }

    char buf[65536];
    size_t n;
    while((n = fread(buf, 1, sizeof(buf), in)) > 0) fwrite(buf, 1, n, out);
    fclose(in);
    return fclose(out) ? -1 : 0;
}
