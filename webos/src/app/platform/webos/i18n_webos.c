#include "util/i18n.h"

#include <SDL.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <webosi18n_C.h>

#define LOCSTR_BUCKETS 256

/* resBundle_getLocString() returns a fresh strdup on every call, so locstr() hands out a cached copy instead, one
 * table per locale. Tables are never freed: the UI keeps these pointers (lv_label_set_text_static, msgbox button
 * maps) and settings re-applies the locale while the launcher is alive. Memory is bounded by the locales loaded. */
typedef struct locstr_entry_t {
    struct locstr_entry_t *next;
    const char *text;
    char msgid[];
} locstr_entry_t;

typedef struct locstr_table_t {
    struct locstr_table_t *next;
    char locale[16];
    locstr_entry_t *buckets[LOCSTR_BUCKETS];
} locstr_table_t;

static ResBundleC *bundle = NULL;
static char locale_[16] = "\0";
static char language[4] = "\0";

/* Guards bundle and the tables: locstr() also runs on worker threads. */
static SDL_mutex *lock = NULL;
static locstr_table_t *tables = NULL;
static locstr_table_t *table = NULL;

static SDL_mutex *i18n_lock(void) {
    static SDL_SpinLock init_lock = 0;
    SDL_AtomicLock(&init_lock);
    if (!lock) {
        lock = SDL_CreateMutex();
    }
    SDL_AtomicUnlock(&init_lock);
    return lock;
}

static uint32_t locstr_hash(const char *s) {
    uint32_t h = 2166136261u;
    for (; *s; s++) {
        h = (h ^ (unsigned char) *s) * 16777619u;
    }
    return h;
}

static locstr_table_t *locstr_table_for(const char *locale) {
    for (locstr_table_t *t = tables; t; t = t->next) {
        if (strcmp(t->locale, locale) == 0) {
            return t;
        }
    }
    locstr_table_t *t = calloc(1, sizeof(locstr_table_t));
    if (!t) {
        return NULL;
    }
    SDL_strlcpy(t->locale, locale, sizeof(t->locale));
    t->next = tables;
    tables = t;
    return t;
}

/* Caller holds lock; bundle and table are set. */
static const char *locstr_lookup(const char *msgid) {
    locstr_entry_t **bucket = &table->buckets[locstr_hash(msgid) % LOCSTR_BUCKETS];
    for (locstr_entry_t *e = *bucket; e; e = e->next) {
        if (strcmp(e->msgid, msgid) == 0) {
            return e->text;
        }
    }
    const char *translated = resBundle_getLocString(bundle, msgid);
    if (!translated) {
        return msgid;
    }
    size_t msgid_size = strlen(msgid) + 1;
    locstr_entry_t *e = malloc(sizeof(locstr_entry_t) + msgid_size);
    if (!e) {
        free((void *) translated);
        return msgid;
    }
    memcpy(e->msgid, msgid, msgid_size);
    e->text = translated;
    e->next = *bucket;
    *bucket = e;
    return translated;
}

const char *locstr(const char *msgid) {
    SDL_mutex *m = i18n_lock();
    SDL_LockMutex(m);
    const char *text = bundle && table ? locstr_lookup(msgid) : msgid;
    SDL_UnlockMutex(m);
    return text;
}

const char *i18n_locale() {
    return locale_;
}

void i18n_setlocale(const char *locale) {
    SDL_mutex *m = i18n_lock();
    SDL_LockMutex(m);
    if (bundle) {
        resBundle_destroy(bundle);
        bundle = NULL;
    }
    table = NULL;
    const char *home = SDL_getenv("HOME");
    if (home) {
        SDL_strlcpy(locale_, locale, sizeof(locale_));
        bundle = resBundle_createWithRootPath(locale, "cstrings.json", home);
        table = locstr_table_for(locale_);
        if (SDL_strlen(locale) > 2) {
            SDL_memcpy(language, locale, 2);
            language[2] = '\0';
        }
    }
    SDL_UnlockMutex(m);
}

const char *app_get_locale_lang() {
    if (!language[0]) return "C";
    return language;
}
