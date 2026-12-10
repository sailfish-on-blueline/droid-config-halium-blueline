/* Qualcomm carrier profile and IMS tool for the Pixel 3 stock Android 12 vendor. */
typedef __SIZE_TYPE__ size_t;

extern void *dlopen(const char *, int);
extern void *dlsym(void *, const char *);
extern const char *dlerror(void);
extern char *getenv(const char *);
extern int printf(const char *, ...);
extern int fflush(void *);
extern void _exit(int) __attribute__((noreturn));
extern int usleep(unsigned int);
extern void *fopen(const char *, const char *);
extern size_t fread(void *, size_t, size_t, void *);
extern int fclose(void *);
extern int strcmp(const char *, const char *);
extern int memcmp(const void *, const void *, size_t);
extern void *memcpy(void *, const void *, size_t);

typedef void (*IndicationCallback)(void *, unsigned int, void *, unsigned int, void *);
typedef void *(*GetService)(int, int, int);

static int (*init)(void *, unsigned int, IndicationCallback, void *, void *,
                  unsigned int, void **);
static int (*raw_request)(void *, unsigned int, void *, unsigned int, void *,
                          unsigned int, unsigned int *, unsigned int);
static int (*typed_request)(void *, unsigned int, void *, unsigned int, void *,
                            unsigned int, unsigned int);
static int (*release)(void *);
static void *services;

enum {
    QMI_TIMEOUT_MS = 4000,
    PDC_GET_SELECTED = 0x22,
    PDC_SET_SELECTED = 0x23,
    PDC_LOAD = 0x26,
    PDC_ACTIVATE = 0x27,
    PDC_GET_INFO = 0x28,
    PROFILE_SIZE = 53780,
    CHUNK_SIZE = 1024,
};

/* PDC uses a length-prefixed configuration ID. These are SHA-1 IDs. */
static const unsigned char wildcard_id[] = {
    20, 0xd5, 0x83, 0x89, 0xea, 0x5e, 0x69, 0x9e, 0x9b, 0x6e, 0xac,
    0xf8, 0xbf, 0x48, 0x1f, 0x2c, 0x87, 0x3c, 0x1d, 0xab, 0x03,
};
static const unsigned char cmcc_id[] = {
    20, 0x11, 0xa4, 0xa0, 0x33, 0xd3, 0x1e, 0x68, 0xbe, 0x7a, 0xed,
    0x2e, 0xcf, 0x72, 0x2f, 0xb0, 0x9e, 0x34, 0x5c, 0x3c, 0x84,
};

struct Response {
    unsigned char bytes[2048];
    unsigned int length;
};

struct PdcClient {
    void *handle;
    struct Response indication;
    unsigned int expected_message;
    int received;
};

static unsigned int get_le(const unsigned char *bytes, unsigned int width)
{
    unsigned int value = 0;
    for (unsigned int i = 0; i < width; ++i)
        value |= (unsigned int)bytes[i] << (8 * i);
    return value;
}

static void put_le(unsigned char *bytes, unsigned int width, unsigned int value)
{
    for (unsigned int i = 0; i < width; ++i)
        bytes[i] = (value >> (8 * i)) & 0xff;
}

static const unsigned char *tlv(const struct Response *response, unsigned int type,
                               unsigned int *length)
{
    for (unsigned int pos = 0; pos + 3 <= response->length;) {
        unsigned int field_length = get_le(response->bytes + pos + 1, 2);
        if (field_length > response->length - pos - 3)
            break;
        if (response->bytes[pos] == type) {
            *length = field_length;
            return response->bytes + pos + 3;
        }
        pos += 3 + field_length;
    }
    *length = 0;
    return 0;
}

static int number(const struct Response *response, unsigned int type, unsigned int width)
{
    unsigned int length;
    const unsigned char *value = tlv(response, type, &length);
    return length == width ? (int)get_le(value, width) : -1;
}

static int request(void *client, unsigned int message, unsigned char *input,
                   unsigned int length, struct Response *response)
{
    response->length = 0;
    int error = raw_request(client, message, input, length, response->bytes,
                            sizeof(response->bytes), &response->length, QMI_TIMEOUT_MS);
    if (error || response->length > sizeof(response->bytes)) {
        printf("QMI 0x%02x transport error %d\n", message, error);
        return 0;
    }
    unsigned int result_length;
    const unsigned char *result = tlv(response, 0x02, &result_length);
    if (result_length == 4 && get_le(result, 2) == 0)
        return 1;
    printf("QMI 0x%02x error %d\n", message,
           result_length == 4 ? (int)get_le(result + 2, 2) : -1);
    return 0;
}

static int connect(void **handle, const char *symbol, int minor,
                   IndicationCallback callback, void *user)
{
    GetService getter = (GetService)dlsym(services, symbol);
    void *service = getter ? getter(1, minor, 6) : 0;
    int error = service ? init(service, 0xffff, callback, user, 0, QMI_TIMEOUT_MS, handle) : -1;
    if (error)
        printf("Could not open %s (%d)\n", symbol, error);
    return error == 0;
}

static int check_baseband(void)
{
    void *client = 0;
    if (!connect(&client, "dms_get_service_object_internal_v01", 0x38, 0, 0))
        return 0;
    struct Response reply;
    unsigned char empty = 0;
    int success = request(client, 0x23, &empty, 0, &reply);
    release(client);
    if (!success)
        return 0;
    static const char tested[] = "MPSS.AT.4.0.c2.17-00194-SDM845_GEN_PACK-2.427504.2";
    unsigned int length;
    const unsigned char *revision = tlv(&reply, 0x01, &length);
    if (length >= sizeof(tested) - 1 && !memcmp(revision, tested, sizeof(tested) - 1))
        return 1;
    printf("This baseband revision differs from the tested Pixel 3 revision\n");
    return 0;
}

static int read_imsa(void)
{
    void *client = 0;
    if (!connect(&client, "imsa_get_service_object_internal_v01", 0x22, 0, 0))
        return 0;

    /* Bind this client to the active logical modem's primary subscription. */
    struct {
        unsigned char valid;
        int subscription;
    } binding = {1, 0};
    int reply[2] = {0};
    int error = typed_request(client, 0x33, &binding, sizeof(binding), reply,
                              sizeof(reply), QMI_TIMEOUT_MS);
    int success = 0;
    if (!error && !reply[0]) {
        unsigned char empty = 0;
        struct Response registration, voice;
        success = request(client, 0x20, &empty, 0, &registration) &&
                  request(client, 0x21, &empty, 0, &voice);
        if (success) {
            printf("IMS registration status=%d technology=%d\n",
                   number(&registration, 0x12, 4), number(&registration, 0x14, 4));
            printf("IMS voice service status=%d technology=%d\n",
                   number(&voice, 0x11, 4), number(&voice, 0x14, 4));
        }
    } else {
        printf("IMSA subscription bind failed (%d, %d)\n", error, reply[1]);
    }
    release(client);
    return success;
}

static int read_nas(int prefer_ps)
{
    void *client = 0;
    if (!connect(&client, "nas_get_service_object_internal_v01", 0xcd, 0, 0))
        return 0;

    unsigned char empty = 0;
    struct Response response;
    int success = request(client, 0x34, &empty, 0, &response);
    if (success) {
        int preference = number(&response, 0x20, 4);
        printf("NAS voice domain preference=%d\n", preference);
        if (prefer_ps && preference == 0) {
            /* Power-cycle duration and packet-switched voice preferred. */
            unsigned char set[] = {0x17, 1, 0, 0, 0x23, 4, 0, 3, 0, 0, 0};
            success = request(client, 0x33, set, sizeof(set), &response);
            for (unsigned int attempt = 0; success && attempt < 10 && preference != 3; ++attempt) {
                usleep(1000000);
                success = request(client, 0x34, &empty, 0, &response);
                if (success)
                    preference = number(&response, 0x20, 4);
            }
            success = success && preference == 3;
            if (success)
                printf("Set packet-switched voice preferred for this modem power cycle\n");
            else
                printf("Could not confirm packet-switched voice preferred\n");
        }
        success = success && preference >= 0;
    }
    if (!prefer_ps) {
        int lte = request(client, 0x4d, &empty, 0, &response);
        if (lte) {
            printf("NAS LTE IMS voice support=%d LTE voice domain=%d\n",
                   number(&response, 0x29, 1), number(&response, 0x2a, 4));
        }
        success = success && lte;
    }
    release(client);
    return success;
}

static void receive_pdc(void *handle, unsigned int message, void *data,
                        unsigned int length, void *user)
{
    (void)handle;
    struct PdcClient *client = user;
    if (message != __atomic_load_n(&client->expected_message, __ATOMIC_ACQUIRE) ||
        length > sizeof(client->indication.bytes))
        return;
    memcpy(client->indication.bytes, data, length);
    client->indication.length = length;
    __atomic_store_n(&client->received, 1, __ATOMIC_RELEASE);
}

static int pdc_request(struct PdcClient *client, unsigned int message,
                       unsigned char *input, unsigned int length)
{
    struct Response ack;
    __atomic_store_n(&client->received, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&client->expected_message, message, __ATOMIC_RELEASE);
    if (!request(client->handle, message, input, length, &ack))
        return 0;
    for (unsigned int i = 0; i < 40 && !__atomic_load_n(&client->received, __ATOMIC_ACQUIRE); ++i)
        usleep(100000);
    if (!__atomic_load_n(&client->received, __ATOMIC_ACQUIRE)) {
        printf("PDC 0x%02x indication timed out\n", message);
        return 0;
    }
    int error = number(&client->indication, 0x01, 2);
    if (error)
        printf("PDC 0x%02x indication error %d\n", message, error);
    return error == 0;
}

static unsigned int add_token(unsigned char *buffer, unsigned int pos, unsigned int token)
{
    buffer[pos++] = 0x10;
    put_le(buffer + pos, 2, 4);
    put_le(buffer + pos + 2, 4, token);
    return pos + 6;
}

static int software_pdc_request(struct PdcClient *client, unsigned int message,
                                const unsigned char *id)
{
    unsigned char input[3 + 4 + sizeof(cmcc_id) + 7] = {0};
    unsigned int id_size = id ? sizeof(cmcc_id) : 0;
    input[0] = 1;
    put_le(input + 1, 2, 4 + id_size);
    put_le(input + 3, 4, 1); /* Software carrier configuration. */
    if (id)
        memcpy(input + 7, id, id_size);
    unsigned int length = add_token(input, 7 + id_size, 0x20264000u + message);
    return pdc_request(client, message, input, length);
}

static int same_profile(const struct Response *reply, unsigned int type,
                        const unsigned char *id)
{
    unsigned int length;
    const unsigned char *profile = tlv(reply, type, &length);
    return length == sizeof(cmcc_id) && !memcmp(profile, id, length);
}

static const char *profile_name(const struct Response *reply, unsigned int type)
{
    if (same_profile(reply, type, cmcc_id))
        return "Volte_OpenMkt-Commercial-CMCC";
    if (same_profile(reply, type, wildcard_id))
        return "WildCard";
    unsigned int length;
    tlv(reply, type, &length);
    return length ? "another profile" : "none";
}

static int stage_profile(struct PdcClient *client, const char *path)
{
    unsigned char profile[PROFILE_SIZE + 1];
    void *file = path ? fopen(path, "rb") : 0;
    if (!file) {
        printf("Could not open the China Mobile profile\n");
        return 0;
    }
    size_t size = fread(profile, 1, sizeof(profile), file);
    fclose(file);
    if (size != PROFILE_SIZE || memcmp(profile, "\177ELF\001\001", 6)) {
        printf("Unexpected China Mobile profile format or size\n");
        return 0;
    }

    for (unsigned int offset = 0; offset < size;) {
        unsigned int remaining = (unsigned int)size - offset;
        unsigned int chunk = remaining < CHUNK_SIZE ? remaining : CHUNK_SIZE;
        unsigned char input[3 + 4 + sizeof(cmcc_id) + 4 + 2 + CHUNK_SIZE + 7] = {0};
        input[0] = 1;
        put_le(input + 1, 2, 4 + sizeof(cmcc_id) + 4 + 2 + chunk);
        put_le(input + 3, 4, 1);
        memcpy(input + 7, cmcc_id, sizeof(cmcc_id));
        unsigned int pos = 7 + sizeof(cmcc_id);
        put_le(input + pos, 4, (unsigned int)size);
        put_le(input + pos + 4, 2, chunk);
        memcpy(input + pos + 6, profile + offset, chunk);
        unsigned int length = add_token(input, pos + 6 + chunk, 0x20264100u + offset / CHUNK_SIZE);
        if (!pdc_request(client, PDC_LOAD, input, length))
            return 0;
        if (number(&client->indication, 0x13, 1) == 1 ||
            number(&client->indication, 0x12, 4) != (int)(remaining - chunk)) {
            printf("PDC reported an incomplete profile transfer\n");
            return 0;
        }
        offset += chunk;
    }
    if (!software_pdc_request(client, PDC_GET_INFO, cmcc_id))
        return 0;
    printf("Modem stored the China Mobile software profile\n");
    return 1;
}

static int change_profile(struct PdcClient *client, const unsigned char *target)
{
    if (same_profile(&client->indication, 0x11, target) &&
        !strcmp(profile_name(&client->indication, 0x12), "none"))
        return 1;
    if (!software_pdc_request(client, PDC_SET_SELECTED, target) ||
        !software_pdc_request(client, PDC_GET_SELECTED, 0))
        return 0;
    if (same_profile(&client->indication, 0x11, target) &&
        !strcmp(profile_name(&client->indication, 0x12), "none"))
        return 1;
    if (!same_profile(&client->indication, 0x12, target)) {
        printf("Could not confirm the pending profile\n");
        return 0;
    }

    software_pdc_request(client, PDC_ACTIVATE, 0);
    return software_pdc_request(client, PDC_GET_SELECTED, 0) &&
           same_profile(&client->indication, 0x11, target) &&
           !strcmp(profile_name(&client->indication, 0x12), "none");
}

static int pdc(const char *action)
{
    struct PdcClient client = {0};
    if (!connect(&client.handle, "pdc_get_service_object_internal_v01", 0x0b, receive_pdc, &client))
        return 0;
    int success = software_pdc_request(&client, PDC_GET_SELECTED, 0);
    if (!success)
        goto done;
    printf("Active carrier profile=%s\n", profile_name(&client.indication, 0x11));
    printf("Pending carrier profile=%s\n", profile_name(&client.indication, 0x12));
    if (!strcmp(action, "status"))
        goto done;

    if (!strcmp(profile_name(&client.indication, 0x11), "another profile") ||
        !strcmp(profile_name(&client.indication, 0x11), "none") ||
        !strcmp(profile_name(&client.indication, 0x12), "another profile")) {
        printf("Expected the tested WildCard or China Mobile carrier profile\n");
        success = 0;
        goto done;
    }
    if (!strcmp(action, "restore")) {
        success = change_profile(&client, wildcard_id);
        if (success)
            printf("Active carrier profile=WildCard\n");
        goto done;
    }
    if (same_profile(&client.indication, 0x11, cmcc_id) &&
        !strcmp(profile_name(&client.indication, 0x12), "none"))
        goto done;

    success = (software_pdc_request(&client, PDC_GET_INFO, cmcc_id) ||
               stage_profile(&client, getenv("BLUELINE_CMCC_MBN"))) &&
              read_nas(1) && software_pdc_request(&client, PDC_GET_SELECTED, 0);
    if (success && !change_profile(&client, cmcc_id)) {
        success = 0;
        printf("Carrier activation did not complete. Restoring WildCard.\n");
        if (!software_pdc_request(&client, PDC_GET_SELECTED, 0) ||
            !change_profile(&client, wildcard_id))
            printf("Could not confirm WildCard recovery. Check status and run restore.\n");
    }
    if (success)
        printf("Active carrier profile=Volte_OpenMkt-Commercial-CMCC\n");

done:
    release(client.handle);
    return success;
}

/* Built without an NDK sysroot. Android toybox supplies Bionic at runtime. */
__attribute__((constructor))
static void run(void)
{
    /* Load the vendor dependencies before reading Bionic's environment. */
    void *cci = dlopen("/vendor/lib64/libqmi_cci.so", 2); /* RTLD_NOW */
    services = dlopen("/vendor/lib64/libqmiservices.so", 2);
    if (!cci || !services) {
        printf("Could not load the stock QMI libraries: %s\n", dlerror());
        fflush(0);
        _exit(1);
    }
    init = (void *)dlsym(cci, "qmi_client_init_instance");
    raw_request = (void *)dlsym(cci, "qmi_client_send_raw_msg_sync");
    typed_request = (void *)dlsym(cci, "qmi_client_send_msg_sync");
    release = (void *)dlsym(cci, "qmi_client_release");

    const char *action = getenv("BLUELINE_CMCC_ACTION");
    int success = 0;
    if (!init || !raw_request || !typed_request || !release) {
        printf("Required Qualcomm QMI functions are unavailable\n");
    } else if (!action) {
        printf("Missing BLUELINE_CMCC_ACTION\n");
    } else if (!strcmp(action, "status")) {
        int profile = pdc(action);
        int nas = read_nas(0);
        success = read_imsa() && nas && profile;
    } else if (!strcmp(action, "activate") || !strcmp(action, "restore")) {
        success = check_baseband() && pdc(action);
    }
    fflush(0);
    _exit(success ? 0 : 1);
}
