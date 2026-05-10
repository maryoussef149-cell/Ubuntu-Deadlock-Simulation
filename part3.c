#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <ctype.h>
#include <termios.h>
#include <fcntl.h>

/* ===== CPU ===== */
long long prev_idle = 0, prev_total = 0;

float get_cpu_usage() {
    FILE *fp = fopen("/proc/stat", "r");
    if (!fp) return 0;

    long long user, nice, system, idle, iowait, irq, softirq;

    fscanf(fp, "cpu %lld %lld %lld %lld %lld %lld %lld",
           &user, &nice, &system, &idle, &iowait, &irq, &softirq);
    fclose(fp);

    long long total = user + nice + system + idle + iowait + irq + softirq;
    long long idle_total = idle + iowait;

    if (prev_total == 0) { 
        prev_total = total;
        prev_idle = idle_total;
        return 0;
    }

    long long delta_total = total - prev_total;
    long long delta_idle = idle_total - prev_idle;

    prev_total = total;
    prev_idle = idle_total;

    return (delta_total == 0) ? 0 :
        (1.0 - (float)delta_idle / delta_total) * 100.0;
}

/* ===== MEMORY ===== */
void get_memory_usage(long *used, long *total) {
    FILE *fp = fopen("/proc/meminfo", "r");
    if (!fp) return;

    char line[256];
    long mem_total = 0, mem_available = 0;

    while (fgets(line, sizeof(line), fp)) {
        if (sscanf(line, "MemTotal: %ld", &mem_total) == 1)
            continue;
        if (sscanf(line, "MemAvailable: %ld", &mem_available) == 1)
            continue;
    }

    fclose(fp);

    *total = mem_total;
    *used = mem_total - mem_available;
}

/* ===== PROCESS COUNT ===== */
int count_processes() {
    DIR *dir = opendir("/proc");
    struct dirent *entry;
    int count = 0;

    if (!dir) return 0;

    while ((entry = readdir(dir))) {
        if (isdigit(entry->d_name[0]))
            count++;
    }

    closedir(dir);
    return count;
}

/* ===== PROCESS LIST ===== */
void list_processes() {
    DIR *dir = opendir("/proc");
    struct dirent *entry;

    if (!dir) return;

    printf("\nPID      NAME\n");
    printf("------------------------------\n");

    while ((entry = readdir(dir))) {
        if (isdigit(entry->d_name[0])) {
            char path[256];
            sprintf(path, "/proc/%s/comm", entry->d_name);

            FILE *fp = fopen(path, "r");
            if (fp) {
                char name[100];
                fgets(name, sizeof(name), fp);
                name[strcspn(name, "\n")] = 0;

                printf("%s\t%s\n", entry->d_name, name);
                fclose(fp);
            }
        }
    }

    closedir(dir);
}
void get_uptime() {
    FILE *fp = fopen("/proc/uptime", "r");
    if (!fp) return;

    float uptime;
    fscanf(fp, "%f", &uptime);
    fclose(fp);

    int hours = uptime / 3600;
    int minutes = ((int)uptime % 3600) / 60;

    printf("Uptime: %dh %dm\n", hours, minutes);
}

/* ===== NON-BLOCKING INPUT ===== */
void set_nonblocking() {
    struct termios ttystate;

    tcgetattr(STDIN_FILENO, &ttystate);
    ttystate.c_lflag &= ~ICANON;
    ttystate.c_lflag &= ~ECHO;
    tcsetattr(STDIN_FILENO, TCSANOW, &ttystate);

    fcntl(STDIN_FILENO, F_SETFL, O_NONBLOCK);
}


void print_bar(float percent) {
    int width = 40;
    int filled = (int)(percent / 100.0 * width);

    printf("[");
    for (int i = 0; i < width; i++) {
        if (i < filled) printf("#");
        else printf(" ");
    }
    printf("] %.2f%%\n", percent);
}

/* ===== MAIN ===== */
int main() {
    set_nonblocking();

    while (1) {
        system("clear");

        float cpu = get_cpu_usage();

        long used, total;
        get_memory_usage(&used, &total);

        int proc_count = count_processes();

        printf("===== MINI HTOP =====\n");
        printf("CPU Usage: ");
        print_bar(cpu);
        float mem_percent = (float)used / total * 100.0;
        printf("Memory Usage: ");
        print_bar(mem_percent);
        printf("Used: %ld KB / %ld KB\n", used, total);
        printf("Processes: %d\n", proc_count);
        get_uptime();

        list_processes();

        printf("\nPress 'q' to quit\n");

        int c = getchar();
        if (c != EOF && c == 'q')
                break;

        sleep(1);
    }

    return 0;
}
