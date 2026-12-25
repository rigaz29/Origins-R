/* The trophies of the two games (trophies.h): the notices, and the lists the menu shows. */
#include "trophies.h"
#include "game_menu.h"
#include "ps3emu/ps3_settings.h"
#include "libs/codec/stb_image.h"
#include "libs/network/sceNpTrophy.h"
#include "libs/system/cellSysutil.h"
#include "libs/video/rsx_d3d12_backend.h"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <thread>

static const char* const k_sets[TROPHY_SETS] = { "NPWR02070", "NPWR02071" };

unsigned char* origins_trophy_icon(const char* trp, int id, int* w, int* h)
{
    char name[16];
    snprintf(name, sizeof name, "TROP%03d.PNG", id);
    size_t n = 0;
    unsigned char* png = ps3_trophy_trp_file(trp, name, &n);
    if (!png) return NULL;
    int c = 0;
    unsigned char* rgba = stbi_load_from_memory(png, (int)n, w, h, &c, 4);
    free(png);
    return rgba;
}

void origins_trophy_icon_free(unsigned char* rgba) { if (rgba) stbi_image_free(rgba); }

int origins_trophies_read(int which, Trophies* t)
{
    memset(t, 0, sizeof *t);
    const char* vfs = getenv("PS3_VFS_ROOT");
    char path[1024];
    snprintf(path, sizeof path, "%s/PS3_GAME/TROPDIR/%s_00/TROPHY.TRP", vfs ? vfs : "", k_sets[which]);
    if (ps3_trophy_set_load(path, (int)cellSysutil_language(), &t->set)) {
        t->set.count = 0;
        return -1;
    }
    /* { "trophies": [ { "id": N, "timestamp": T }, ... ] }, one a line */
    sceNpTrophyStorageFile(NULL, k_sets[which], 1, path, sizeof path);
    if (FILE* f = fopen(path, "r")) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            const char* p = strstr(line, "\"id\":");
            if (!p) continue;
            const unsigned long id = strtoul(p + 5, NULL, 10);
            if (id >= (unsigned long)t->set.count || t->won[id]) continue;
            t->won[id] = 1;
            t->won_n++;
            if (const char* q = strstr(line, "\"timestamp\":")) t->when[id] = strtoll(q + 12, NULL, 10);
        }
        fclose(f);
    }
    return 0;
}

/* --- the notices: made in the order they came on a thread of their own, for the title need not wait for the pictures --- */
struct Notice {
    std::string trp, name;
    int id, grade;
};
static std::mutex s_mu;
static std::condition_variable s_cv;
static std::deque<Notice> s_queue;

static void notice_worker(void)
{
    for (;;) {
        Notice n;
        {
            std::unique_lock<std::mutex> lk(s_mu);
            s_cv.wait(lk, [] { return !s_queue.empty(); });
            n = std::move(s_queue.front());
            s_queue.pop_front();
        }
        static const char* const captions[] = { "Trophy earned", "Platinum trophy earned", "Gold trophy earned",
                                                "Silver trophy earned", "Bronze trophy earned" };
        char caption[96];
        origins_menu_text(captions[n.grade >= 1 && n.grade <= 4 ? n.grade : 0], caption, sizeof caption);
        int w = 0, h = 0;
        unsigned char* icon = origins_trophy_icon(n.trp.c_str(), n.id, &w, &h);
        rsx_d3d12_backend_trophy(caption, n.name.c_str(), n.grade, icon, w, h);
        origins_trophy_icon_free(icon);
    }
}

/* The runtime's observer: on the title's thread that won the trophy. */
static void on_unlock(const PS3TrophySet* set, int id)
{
    const PS3TrophyEntry* t = ps3_trophy_set_entry(set, id);
    if (!t || !ps3_settings_bool("trophies", "notices", "ORIGINS_TROPHY_NOTICES", 1)) return;
    {
        std::lock_guard<std::mutex> lk(s_mu);
        s_queue.push_back({ set->path, t->name, id, t->grade });
    }
    s_cv.notify_one();
}

void origins_trophies_start(int program)
{
    std::thread(notice_worker).detach();
    sceNpTrophy_unlock_observer = on_unlock;
    const char* demo = getenv("ORIGINS_TROPHY_DEMO");
    static Trophies t;
    if (!demo || origins_trophies_read(program == 2 ? TROPHIES_GOS : TROPHIES_COO, &t)) return;
    for (char* end; *demo; demo = end) {
        const long id = strtol(demo, &end, 10);
        if (end == demo) end++;
        else on_unlock(&t.set, (int)id);
    }
}
