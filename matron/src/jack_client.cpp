#include <atomic>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <jack/jack.h>

#include "jack_client.h"

static jack_client_t *jack_client;
static pthread_rwlock_t client_lock = PTHREAD_RWLOCK_INITIALIZER;
double jack_sample_rate;

std::atomic<uint32_t> xrun_count{0};

// maintain a 64-bit frame counter from jack's 32-bit frame time.
// extends wraparound at 48khz from ~25 hours to millions of years.
static uint64_t g_last_total_frames = 0ULL;

// protects access to g_last_total_frames.
// a mutex is safe here as time is not read from the audio thread.
static pthread_mutex_t g_time_lock = PTHREAD_MUTEX_INITIALIZER;

static int xrun_callback(void *) {
    std::atomic_fetch_add(&xrun_count, 1);
    return 0;
}

static const char **copy_port_list(const char **ports) {
    if (ports == NULL) {
        return NULL;
    }
    size_t count = 0;
    while (ports[count] != NULL) {
        ++count;
    }
    const size_t name_size = jack_port_name_size();
    const char **copy = (const char **)malloc((count + 1) * sizeof(*copy) + count * name_size);
    if (copy != NULL) {
        char *name = (char *)(copy + count + 1);
        for (size_t i = 0; i < count; ++i) {
            copy[i] = name;
            strncpy(name, ports[i], name_size - 1);
            name[name_size - 1] = '\0';
            name += name_size;
        }
        copy[count] = NULL;
    }
    jack_free(ports);
    return copy;
}

int jack_client_init() {
    jack_client_t *client = jack_client_open("matron-clock", JackNoStartServer, NULL);
    if (client == NULL) {
        fprintf(stderr, "failed to create JACK client\n");
        return 1;
    }

    jack_set_xrun_callback(client, &xrun_callback, 0);
    if (jack_activate(client)) {
        fprintf(stderr, "failed to activate JACK client");
        jack_client_close(client);
        return 1;
    }
    jack_sample_rate = (float)jack_get_sample_rate(client);
    jack_client = client;
    return 0;
}

void jack_client_deinit() {
    pthread_rwlock_wrlock(&client_lock);
    if (jack_client != NULL) {
        jack_client_close(jack_client);
        jack_client = NULL;
    }
    pthread_rwlock_unlock(&client_lock);
}

float jack_client_get_cpu_load() {
    pthread_rwlock_rdlock(&client_lock);
    float load = jack_client != NULL ? jack_cpu_load(jack_client) : 0;
    pthread_rwlock_unlock(&client_lock);
    return load;
}

uint32_t jack_client_get_xrun_count() {
    uint32_t count = std::atomic_exchange(&xrun_count, 0);
    return count;
}

double jack_client_get_current_time() {
    pthread_rwlock_rdlock(&client_lock);
    pthread_mutex_lock(&g_time_lock);

    if (jack_client == NULL) {
        double last = (double)g_last_total_frames / jack_sample_rate;
        pthread_mutex_unlock(&g_time_lock);
        pthread_rwlock_unlock(&client_lock);
        return last;
    }

    uint32_t current_frames = (uint32_t)jack_frame_time(jack_client);

    uint32_t last_frames_32 = (uint32_t)g_last_total_frames;

    // calculate delta using modulo arithmetic properties
    int32_t delta = (int32_t)(current_frames - last_frames_32);

    // only advance if delta is positive.
    // ignores backward jitter or extremely long stalls (>12h).
    if (delta > 0) {
        g_last_total_frames += (uint64_t)delta;
    }

    uint64_t result = g_last_total_frames;

    pthread_mutex_unlock(&g_time_lock);

    double time = (double)result / jack_sample_rate;
    pthread_rwlock_unlock(&client_lock);
    return time;
}

const char **jack_client_get_input_ports() {
    pthread_rwlock_rdlock(&client_lock);
    const char **ports = jack_client != NULL ? copy_port_list(jack_get_ports(jack_client, NULL, NULL, JackPortIsInput)) : NULL;
    pthread_rwlock_unlock(&client_lock);
    return ports;
}

const char **jack_client_get_output_ports() {
    pthread_rwlock_rdlock(&client_lock);
    const char **ports = jack_client != NULL ? copy_port_list(jack_get_ports(jack_client, NULL, NULL, JackPortIsOutput)) : NULL;
    pthread_rwlock_unlock(&client_lock);
    return ports;
}

const char **jack_client_get_port_connections(const char *port_name) {
    pthread_rwlock_rdlock(&client_lock);
    const jack_port_t *port = jack_client != NULL ? jack_port_by_name(jack_client, port_name) : NULL;
    const char **connections = port != NULL ? copy_port_list(jack_port_get_all_connections(jack_client, port)) : NULL;
    pthread_rwlock_unlock(&client_lock);
    return connections;
}

bool jack_client_connect(const char *source_name, const char *destination_name) {
    pthread_rwlock_rdlock(&client_lock);
    bool ok = jack_client != NULL && jack_connect(jack_client, source_name, destination_name) == 0;
    pthread_rwlock_unlock(&client_lock);
    return ok;
}

bool jack_client_disconnect(const char *source_name, const char *destination_name) {
    pthread_rwlock_rdlock(&client_lock);
    bool ok = jack_client != NULL && jack_disconnect(jack_client, source_name, destination_name) == 0;
    pthread_rwlock_unlock(&client_lock);
    return ok;
}

void jack_client_free_port_list(const char **list) {
    free(list);
}

#ifdef NORNS_TEST
void jack_client_test_set_time_state(uint64_t frames) {
    pthread_mutex_lock(&g_time_lock);
    g_last_total_frames = frames;
    pthread_mutex_unlock(&g_time_lock);
}

void jack_client_test_reset_time_state(void) {
    jack_client_test_set_time_state(0ULL);
}
#endif // NORNS_TEST
