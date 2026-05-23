#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <grp.h>
#include <pwd.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <limits.h>

static int err_code;
static bool count_only = false;
static long long print_count = 0;
static bool human_readable = false;

/*
 * here are some function signatures and macros that may be helpful.
 */

void handle_error(char* fullname, char* action);
bool test_file(char* pathandname);
bool is_dir(char* pathandname);
const char* ftype_to_str(mode_t mode);
void list_file(char* pathandname, char* name, bool list_long);
void list_dir(char* dirname, bool list_long, bool list_all, bool recursive);

/*
 * You can use the NOT_YET_IMPLEMENTED macro to error out when you reach parts
 * of the code you have not yet finished implementing.
 */
#define NOT_YET_IMPLEMENTED(msg)                  \
    do {                                          \
        printf("Not yet implemented: " msg "\n"); \
        exit(255);                                \
    } while (0)

/*
 * PRINT_ERROR: This can be used to print the cause of an error returned by a
 * system call. It can help with debugging and reporting error causes to
 * the user. Example usage:
 *     if ( error_condition ) {
 *        PRINT_ERROR();
 *     }
 */
#define PRINT_ERROR(progname, what_happened, pathandname)               \
    do {                                                                \
        printf("%s: %s %s: %s\n", progname, what_happened, pathandname, \
               strerror(errno));                                        \
    } while (0)

/* PRINT_PERM_CHAR:
 *
 * This will be useful for -l permission printing.  It prints the given
 * 'ch' if the permission exists, or "-" otherwise.
 * Example usage:
 *     PRINT_PERM_CHAR(sb.st_mode, S_IRUSR, "r");
 */
#define PRINT_PERM_CHAR(mode, mask, ch) printf("%s", (mode & mask) ? ch : "-");

/*
 * Get username for uid. Return 1 on failure, 0 otherwise.
 */
static int uname_for_uid(uid_t uid, char* buf, size_t buflen) {
    struct passwd* p = getpwuid(uid);
    if (p == NULL) {
        return 1;
    }
    strncpy(buf, p->pw_name, buflen);
    return 0;
}

/*
 * Get group name for gid. Return 1 on failure, 0 otherwise.
 */
static int group_for_gid(gid_t gid, char* buf, size_t buflen) {
    struct group* g = getgrgid(gid);
    if (g == NULL) {
        return 1;
    }
    strncpy(buf, g->gr_name, buflen);
    return 0;
}

/*
 * Format the supplied `struct timespec` in `ts` (e.g., from `stat.st_mtime`) as a
 * string in `char *out`. Returns the length of the formatted string (see, `man
 * 3 strftime`).
 */
static size_t date_string(struct timespec* ts, char* out, size_t len) {
    struct timespec now;
    timespec_get(&now, TIME_UTC);
    struct tm* t = localtime(&ts->tv_sec);
    if (now.tv_sec < ts->tv_sec) {
        // Future time, treat with care.
        return strftime(out, len, "%b %e %Y", t);
    } else {
        time_t difference = now.tv_sec - ts->tv_sec;
        if (difference < 31556952ull) {
            return strftime(out, len, "%b %e %H:%M", t);
        } else {
            return strftime(out, len, "%b %e %Y", t);
        }
    }
}

/*
 * Print help message and exit.
 */
static void help() {
    /* TODO: add to this */
    printf("ls: List files\n");
    printf("\t--help: Print this help\n");
    exit(0);
}

/*
 * call this when there's been an error.
 * The function should:
 * - print a suitable error message (this is already implemented)
 * - set appropriate bits in err_code
 */
void handle_error(char* what_happened, char* fullname) {
    PRINT_ERROR("ls", what_happened, fullname);

    err_code = 72;
    return;
}

/*
 * test_file():
 * test whether stat() returns successfully and if not, handle error.
 * Use this to test for whether a file or dir exists
 */
bool test_file(char* pathandname) {
    struct stat sb;
    if (stat(pathandname, &sb)) {
        handle_error("cannot access", pathandname);
        return false;
    }
    return true;
}

/*
 * is_dir(): tests whether the argument refers to a directory.
 * precondition: test_file() returns true. that is, call this function
 * only if test_file(pathandname) returned true.
 */
bool is_dir(char* pathandname) {
    struct stat sb;
    if (stat(pathandname, &sb)) {
       
        return false;
    }
    return S_ISDIR(sb.st_mode);
}

/* convert the mode field in a struct stat to a file type, for -l printing */
const char* ftype_to_str(mode_t mode) {
    if (S_ISLNK(mode)) return "l";
    if (S_ISREG(mode)) return "-";
    if (S_ISDIR(mode)) return "d";
    return "?";
}

static void human_size(off_t size, char* buf, size_t len) {
    if (size < 1024) {
        snprintf(buf, len, "%lld", (long long)size);
        return;
    }
    double s = (double)size;
    int u = 0; 
    const char units[] = {'K', 'M', 'G', 'T'};
    while (s >= 1024.0 && u < (int)(sizeof(units)/sizeof(units[0]))) {
        s /= 1024.0;
        u++;
    }
    char unit = units[u-1];
    if (s >= 10.0)
        snprintf(buf, len, "%.0f%c", s, unit);
    else
        snprintf(buf, len, "%.1f%c", s, unit);
}

/* list_file():
 * implement the logic for listing a single file.
 * This function takes:
 *   - pathandname: the directory name plus the file name.
 *   - name: just the name "component".
 *   - list_long: a flag indicated whether the printout should be in
 *   long mode.
 *
 *   The reason for this signature is convenience: some of the file-outputting
 *   logic requires the full pathandname (specifically, testing for a directory
 *   so you can print a '/' and outputting in long mode), and some of it
 *   requires only the 'name' part. So we pass in both. An alternative
 *   implementation would pass in pathandname and parse out 'name'.
 */
void list_file(char* pathandname, char* name, bool list_long) {
    struct stat sb;
    if (lstat(pathandname, &sb)) {
        handle_error("cannot access", pathandname);
        return;
    }

    if (count_only) {
   
        print_count++;
        return;
    }

    if (!list_long) {
        if (S_ISDIR(sb.st_mode) && strcmp(name, ".") != 0 && strcmp(name, "..") != 0)
            printf("%s/\n", name);
        else
            printf("%s\n", name);
        return;
    }


    printf("%s", ftype_to_str(sb.st_mode));
    PRINT_PERM_CHAR(sb.st_mode, S_IRUSR, "r");
    PRINT_PERM_CHAR(sb.st_mode, S_IWUSR, "w");
    PRINT_PERM_CHAR(sb.st_mode, S_IXUSR, "x");
    PRINT_PERM_CHAR(sb.st_mode, S_IRGRP, "r");
    PRINT_PERM_CHAR(sb.st_mode, S_IWGRP, "w");
    PRINT_PERM_CHAR(sb.st_mode, S_IXGRP, "x");
    PRINT_PERM_CHAR(sb.st_mode, S_IROTH, "r");
    PRINT_PERM_CHAR(sb.st_mode, S_IWOTH, "w");
    PRINT_PERM_CHAR(sb.st_mode, S_IXOTH, "x");


    printf(" %lu", (unsigned long)sb.st_nlink);


    char userbuf[128];
    char groupbuf[128];
    int have_uname = 0, have_gname = 0;
   
    have_uname = (uname_for_uid(sb.st_uid, userbuf, sizeof(userbuf)) == 0);
    have_gname = (group_for_gid(sb.st_gid, groupbuf, sizeof(groupbuf)) == 0);
    if (have_uname)
        printf(" %s", userbuf);
    else
        printf(" %u", (unsigned)sb.st_uid);

    if (have_gname)
        printf(" %s", groupbuf);
    else
        printf(" %u", (unsigned)sb.st_gid);

    if (!have_uname || !have_gname) {
        err_code = 96;
    }

    if (human_readable) {
        char hbuf[32];
        human_size(sb.st_size, hbuf, sizeof(hbuf));
        printf(" %s", hbuf);
    } else {
        printf(" %lld", (long long)sb.st_size);
    }

    /* time */
    char datestr[64];
    struct timespec ts;
#ifdef __APPLE__
    ts.tv_sec = sb.st_mtimespec.tv_sec;
    ts.tv_nsec = sb.st_mtimespec.tv_nsec;
#else
    ts = sb.st_mtim;
#endif
    date_string(&ts, datestr, sizeof(datestr));
    printf(" %s", datestr);

    
    if (S_ISDIR(sb.st_mode) && strcmp(name, ".") != 0 && strcmp(name, "..") != 0) {
        printf(" %s/", name);
    } else {
        printf(" %s", name);
    }

    if (S_ISLNK(sb.st_mode)) {
        char tgt[PATH_MAX + 1];
        ssize_t r = readlink(pathandname, tgt, PATH_MAX);
        if (r >= 0) {
            tgt[r] = '\0';
            printf(" -> %s", tgt);
        }
    }
    printf("\n");
}

/* list_dir():
 * implement the logic for listing a directory.
 * This function takes:
 *    - dirname: the name of the directory
 *    - list_long: should the directory be listed in long mode?
 *    - list_all: are we in "-a" mode?
 *    - recursive: are we supposed to list sub-directories?
 */
void list_dir(char* dirname, bool list_long, bool list_all, bool recursive) {
    DIR* dp = opendir(dirname);
    if (dp == NULL) {
        handle_error("cannot access", dirname);
        return;
    }


    struct dirent* de;
    size_t cap = 64;
    size_t n = 0;
    char** names = malloc(cap * sizeof(char*));
    if (!names) { closedir(dp); return; }

    while ((de = readdir(dp)) != NULL) {
        char* dname = de->d_name;
        if (!list_all && dname[0] == '.') continue;
        if (n == cap) {
            cap *= 2;
            names = realloc(names, cap * sizeof(char*));
            if (!names) { closedir(dp); return; }
        }
        names[n++] = strdup(dname);
    }
    closedir(dp);

    /* sort names */
    qsort(names, n, sizeof(char*), (int (*)(const void*, const void*))strcmp);

    for (size_t i = 0; i < n; i++) {
        char* nm = names[i];
        char path[PATH_MAX];
        if (strcmp(dirname, ".") == 0) {
            snprintf(path, sizeof(path), "%s", nm);
        } else {
            snprintf(path, sizeof(path), "%s/%s", dirname, nm);
        }
        list_file(path, nm, list_long);
    }

    if (recursive) {
        for (size_t i = 0; i < n; i++) {
            char* nm = names[i];
            if (strcmp(nm, ".") == 0 || strcmp(nm, "..") == 0) continue;
            char path[PATH_MAX];
            if (strcmp(dirname, ".") == 0) {
                snprintf(path, sizeof(path), "%s", nm);
            } else {
                snprintf(path, sizeof(path), "%s/%s", dirname, nm);
            }
            struct stat sb;
            if (stat(path, &sb) == 0 && S_ISDIR(sb.st_mode)) {
                if (!count_only) printf("\n%s:\n", path);
                list_dir(path, list_long, list_all, recursive);
            }
        }
    }

    for (size_t i = 0; i < n; i++) free(names[i]);
    free(names);
}

int main(int argc, char* argv[]) {
   
    int opt;
    err_code = 0;
    bool list_long = false, list_all = false;
    bool list_recursive = false;
    // We make use of getopt_long for argument parsing, and this
    // (single-element) array is used as input to that function. The `struct
    // option` helps us parse arguments of the form `--FOO`. Refer to `man 3
    // getopt_long` for more information.
    struct option opts[] = {
        {.name = "help", .has_arg = 0, .flag = NULL, .val = '\a'}};

    // This loop is used for argument parsing. Refer to `man 3 getopt_long` to
    // better understand what is going on here.
    while ((opt = getopt_long(argc, argv, "1alnR", opts, NULL)) != -1) {
        switch (opt) {
            case '\a':
                // Handle the case that the user passed in `--help`. (In the
                // long argument array above, we used '\a' to indicate this
                // case.)
                help();
                break;
            case '1':
                // Safe to ignore since this is default behavior for our version
                // of ls.
                break;
            case 'a':
                list_all = true;
                break;
            case 'l':
                list_long = true;
                break;
            case 'h':
                human_readable = true;
                break;
            case 'R':
                
                break;
            case 'n':

                count_only = true;
                break;
            
            default:
                printf("Unimplemented flag %d\n", opt);
                break;
        }
    }

    
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] != '-') continue;
        for (int j = 1; argv[i][j]; j++) {
            if (argv[i][j] == 'R') list_recursive = true;
            if (argv[i][j] == 'h') human_readable = true;
        }
    }

    
    if (optind >= argc) {
        if (list_recursive) {
            if (!count_only) printf(".%s:\n", "");
            list_dir(".", list_long, list_all, true);
        } else {
            list_dir(".", list_long, list_all, false);
        }
    } else {
        int narg = argc - optind;
        
        for (int i = optind; i < argc; i++) {
            char* arg = argv[i];
            struct stat sb;
            if (stat(arg, &sb) != 0) {
                handle_error("cannot access", arg);
                continue;
            }
            if (!S_ISDIR(sb.st_mode)) {
                list_file(arg, arg, list_long);
            }
        }

    
        bool first_dir = true;
        for (int i = optind; i < argc; i++) {
            char* arg = argv[i];
            struct stat sb;
            if (stat(arg, &sb) != 0) continue;
            if (S_ISDIR(sb.st_mode)) {
                if (!count_only) {
                    if (narg > 1 || list_recursive) {
                        if (!first_dir) printf("\n");
                        printf("%s:\n", arg);
                    }
                }
                list_dir(arg, list_long, list_all, list_recursive);
                first_dir = false;
            }
        }
    }

    if (count_only) {
        printf("%lld\n", print_count);
    }

    exit(err_code);
}