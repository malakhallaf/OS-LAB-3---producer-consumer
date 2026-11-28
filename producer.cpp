#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <semaphore.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <ctime>
#include <cstring>
#include <csignal>

volatile sig_atomic_t running = 1;

void handleSignal (int sigNum)
{
    running = 0;
}

struct bufferItem {
    char name[11];
    double price;
};

struct sharedBuffer {
    int capacity;
    int nextProdWrite;
    int consReadNext;
    sem_t mutex;
    sem_t isEmpty;
    sem_t isFull;
    bufferItem buffer[];
};

void printDateTime(const char* commodity)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm* t = localtime(&ts.tv_sec);

    fprintf(stderr, "%04d/%02d/%02d %02d:%02d:%02d %s: ",
            t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
            t->tm_hour, t->tm_min, t->tm_sec, commodity);
}

int main(int argc, char* argv[])
{
if (argc != 6)
{
    fprintf(stderr, "USAGE: %s <name> <mean> <stddev> <sleep_ms> <buffer_size>\n", argv[0]);
    return 1;
}

char *end1, *end2, *end3, *end4;
const char* commodity = argv[1];
double mean = std::strtod(argv[2], &end1);
double stddev = std::strtod(argv[3], &end2);
int sleep_ms = std::strtol(argv[4], &end3, 10);
int N = std::strtol(argv[5], &end4, 10);

if (*end1 != '\0' || *end2 != '\0' || *end3 != '\0' || *end4 != '\0' || N <= 0 || sleep_ms < 0 || stddev < 0)
{
    fprintf(stderr, "invalid arguments\n");
    return 1;
}

size_t shm_size = sizeof(sharedBuffer) + N * sizeof(bufferItem);

int fd = shm_open("/shared_buffer", O_CREAT|O_EXCL|O_RDWR, 0666);
bool created = false;
if (fd == -1)
{
    if (errno == EEXIST)
    {
        fd = shm_open("/shared_buffer", O_RDWR, 0666);
        if (fd == -1)
        {
            perror("shm_open");
            return 1;
        }
    }
    else
    {
        perror("shm_open");
        return 1;
    }
}
else
{
    created = true;
    if (ftruncate(fd, shm_size) == -1)
    {
        perror("ftruncate");
        return 1;
    }
}

sharedBuffer* shared = static_cast<sharedBuffer*>(mmap(NULL, shm_size, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0));
if (shared == MAP_FAILED)
{
    perror("mmap");
    return 1;
}
close(fd);

if (created)
{
    if (sem_init(&shared->mutex, 1, 1) == -1 || sem_init(&shared->isEmpty, 1, N) == -1 || sem_init(&shared->isFull, 1, 0) == -1)
    {
        perror("sem_init");
        return 1;
    }
    shared->capacity = N;
}
else
{
    int retries = 0;
    while (shared->capacity == 0 && retries < 100)
    {
        usleep(1000);
        retries++;
    }
    if (shared->capacity != N)
    {
        fprintf(stderr, "%d does not match size of already existing buffer\n", N);
        munmap(shared, shm_size);
        return 1;
    }
}

std::default_random_engine generator(std::random_device{}());
std::normal_distribution<double> distribution(mean, stddev);

struct sigaction sa{};
sa.sa_handler = handleSignal;
sigemptyset(&sa.sa_mask);
sa.sa_flags = 0;
sigaction(SIGINT, &sa, nullptr);
sigaction(SIGTERM, &sa, nullptr);

while (running)
{
    double price = distribution(generator);

    printDateTime(commodity);
    fprintf(stderr, "generating a new value %.2lf\n", price);

    printDateTime(commodity);
    fprintf(stderr, "trying to get mutex on shared buffer\n");

    if (sem_wait(&shared->isEmpty) == -1)
    {
        break;
    }
    if (sem_wait(&shared->mutex) == -1)
    {
        sem_post(&shared->isEmpty);
        break;
    }    
    printDateTime(commodity);
    fprintf(stderr, "placing %.2lf on shared buffer\n", price);

    std::strncpy(shared->buffer[shared->nextProdWrite].name, commodity, 10);
    shared->buffer[shared->nextProdWrite].name[10] = '\0';
    shared->buffer[shared->nextProdWrite].price = price;
    shared->nextProdWrite = (shared->nextProdWrite + 1) % N;

    sem_post(&shared->mutex);
    sem_post(&shared->isFull);

    printDateTime(commodity);
    fprintf(stderr, "sleeping for %d ms\n", sleep_ms);

    usleep(sleep_ms * 1000);
}
munmap(shared, shm_size);
return 0;
}