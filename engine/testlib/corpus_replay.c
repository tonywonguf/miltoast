/* Replay a fuzz corpus directory as a normal test (idea from grpc fuzzer_corpus_test).
 * Usage: corpus_replay DIR
 * It calls LLVMFuzzerTestOneInput on every regular file of DIR, sorted by name.
 * It exits 1 if the directory has no files, so a wrong path never passes by accident.
 * Link it with engine/fuzz_diff.c built with -DMT_LIBFUZZER. */
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s CORPUS_DIR\n", argv[0]);
        return 2;
    }
    DIR *dir = opendir(argv[1]);
    if (!dir) {
        perror(argv[1]);
        return 1;
    }
    char **names = NULL;
    size_t count = 0, cap = 0;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (entry->d_name[0] == '.') continue;
        if (count == cap) {
            cap = cap ? cap * 2 : 16;
            names = realloc(names, cap * sizeof(*names));
            if (!names) return 1;
        }
        size_t len = strlen(entry->d_name) + 1;
        names[count] = malloc(len);
        if (!names[count]) return 1;
        memcpy(names[count++], entry->d_name, len);
    }
    closedir(dir);
    if (count) qsort(names, count, sizeof(*names), by_name);

    size_t replayed = 0;
    for (size_t i = 0; i < count; ++i) {
        char path[4096];
        snprintf(path, sizeof(path), "%s/%s", argv[1], names[i]);
        struct stat st;
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        FILE *f = fopen(path, "rb");
        if (!f) {
            perror(path);
            return 1;
        }
        uint8_t *buf = malloc((size_t)st.st_size + 1);
        size_t n = buf ? fread(buf, 1, (size_t)st.st_size, f) : 0;
        fclose(f);
        if (!buf || n != (size_t)st.st_size) {
            fprintf(stderr, "cannot read %s\n", path);
            return 1;
        }
        printf("replay %s (%zu bytes)\n", names[i], n);
        fflush(stdout);
        LLVMFuzzerTestOneInput(buf, n); /* aborts on failure */
        free(buf);
        free(names[i]);
        ++replayed;
    }
    free(names);
    if (replayed == 0) {
        fprintf(stderr, "corpus %s is empty: that is a failure\n", argv[1]);
        return 1;
    }
    printf("corpus_replay: %zu inputs ok\n", replayed);
    return 0;
}
