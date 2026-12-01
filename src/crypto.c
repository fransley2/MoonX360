#include "crypto.h"
#include "config.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <mbedtls/entropy.h>
#include <mbedtls/hmac_drbg.h>
#include <mbedtls/rsa.h>
#include <mbedtls/sha256.h>
#include <mbedtls/version.h>
#include <mbedtls/x509_crt.h>

#ifdef _XBOX
/* Xbox 360 SDK build: mbedTLS 2.16, real OS threads, XNet for randomness. */
#  include <xtl.h>
#else
#  include <xb360/xb360.h>
#  include "../compat/xthread.h"
#  include <mbedtls/platform_time.h>
#  include <ppc/timebase.h>
#  include <xenon_nand/xenon_config.h>
#endif

#define CERT_FILE "client.pem"
#define KEY_FILE  "key.pem"

static mbedtls_entropy_context entropy;
static mbedtls_ctr_drbg_context drbg;
static bool rng_seeded;

/* Called by mbedTLS (MBEDTLS_ENTROPY_HARDWARE_ALT), which is C even when this
 * file is compiled as C++ (SDK build). */
#ifdef __cplusplus
extern "C"
#endif
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen);

#ifdef _XBOX

/* Entropy source for MBEDTLS_ENTROPY_HARDWARE_ALT: the system's RNG. */
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
    (void)data;
    if (XNetRandom(output, (UINT)len) != 0)
        return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    *olen = len;
    return 0;
}

/* Threads are preemptive here, so nothing needs to yield. */
static void rng_yield(void)
{
}

/* The console's Ethernet MAC address. */
static void get_mac(unsigned char mac[6])
{
    XNADDR addr;

    memset(mac, 0, 6);
    if (XNetGetTitleXnAddr(&addr) != XNET_GET_XNADDR_PENDING)
        memcpy(mac, addr.abEnet, 6);
}

static uint64_t timestamp(void)
{
    LARGE_INTEGER t;

    QueryPerformanceCounter(&t);
    return (uint64_t)t.QuadPart;
}

/* A title can't read the CPU key, so the identity is random and kept in
 * storage (the app's folder, which is always writable from the dashboard). */
static bool derive_console_seed(unsigned char seed[32])
{
    (void)seed;
    return false;
}

#else

/*
 * Entropy source for MBEDTLS_ENTROPY_HARDWARE_ALT. The console exposes no
 * hardware RNG to libxenon, so this harvests timebase jitter from memory
 * and cache timing. Its quality is unproven, but it only has to protect
 * pairing nonces and the per-session AES keys on a local network.
 */
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
    static volatile uint32_t scratch[4096];
    size_t i;
    (void)data;

    for (i = 0; i < len; i++) {
        uint8_t acc = 0;
        int bit;

        for (bit = 0; bit < 8; bit++) {
            uint64_t t0 = mftb();
            uint32_t j, n = (uint32_t)(t0 & 0x3F) + 16;

            for (j = 0; j < n; j++)
                scratch[(j * 97 + (uint32_t)t0) & 4095] += j;
            acc = (uint8_t)((acc << 1) | ((mftb() - t0) & 1));
        }
        output[i] = acc;
    }
    *olen = len;
    return 0;
}

mbedtls_ms_time_t mbedtls_ms_time(void)
{
    return (mbedtls_ms_time_t)(mftb() / (PPC_TIMEBASE_FREQ / 1000));
}

/* RSA key generation runs for seconds without any other reason to yield to
 * the other coroutines; this keeps the UI's spinner moving while it does. */
static void rng_yield(void)
{
    xthread_yield();
}

static void get_mac(unsigned char mac[6])
{
    xenon_config_get_mac_addr(mac);
}

static uint64_t timestamp(void)
{
    return mftb();
}

/*
 * Seed for the console's deterministic client identity: SHA-256 over a fixed
 * label and the per-console CPU key from the eFuses. The key never leaves the
 * console and can't be recovered from the seed or the certificate.
 */
static bool derive_console_seed(unsigned char seed[32])
{
    static const char label[] = "Moonlight-Xbox360 client identity v1";
    unsigned char cpu_key[16];
    mbedtls_sha256_context sha;
    bool all_zero = true, all_ones = true;
    int i;

    cpu_get_key(cpu_key);
    for (i = 0; i < 16; i++) {
        all_zero &= cpu_key[i] == 0x00;
        all_ones &= cpu_key[i] == 0xFF;
    }
    if (all_zero || all_ones)
        return false;   /* fuses unreadable */

    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);
    mbedtls_sha256_update(&sha, (const unsigned char *)label, sizeof(label) - 1);
    mbedtls_sha256_update(&sha, cpu_key, sizeof(cpu_key));
    mbedtls_sha256_finish(&sha, seed);
    mbedtls_sha256_free(&sha);
    memset(cpu_key, 0, sizeof(cpu_key));
    return true;
}

#endif

static int hmac_rng_yield(void *p, unsigned char *out, size_t len)
{
    rng_yield();
    return mbedtls_hmac_drbg_random(p, out, len);
}

#ifdef _XBOX
static CRITICAL_SECTION shared_rng_lock;
static bool rng_lock_initialized;
#endif
int crypto_rng_callback(void *context,unsigned char *out,size_t len)
{
#ifdef _XBOX
    if (!rng_lock_initialized)
        return MBEDTLS_ERR_CTR_DRBG_ENTROPY_SOURCE_FAILED;
    EnterCriticalSection(&shared_rng_lock);
#endif
    int result = rng_seeded ? mbedtls_ctr_drbg_random((mbedtls_ctr_drbg_context *)context, out, len)
                            : MBEDTLS_ERR_CTR_DRBG_ENTROPY_SOURCE_FAILED;
#ifdef _XBOX
    LeaveCriticalSection(&shared_rng_lock);
#endif
    return result;
}

static int ctr_rng_yield(void *p, unsigned char *out, size_t len)
{
    rng_yield();
    return crypto_rng_callback(p, out, len);
}

bool crypto_init(void)
{
#ifdef _XBOX
    if (!rng_lock_initialized) {
        InitializeCriticalSection(&shared_rng_lock);
        rng_lock_initialized = true;
    }
    EnterCriticalSection(&shared_rng_lock);
#endif
    if (!rng_seeded) {
        unsigned char personal[16] = {0};
        uint64_t tb = timestamp();

        /* Personalise with the console's MAC so two consoles never share a stream. */
        get_mac(personal);
        memcpy(personal + 8, &tb, sizeof(tb));

        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&drbg);
        rng_seeded = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy, personal, sizeof(personal)) == 0;
        if (!rng_seeded) {
            mbedtls_ctr_drbg_free(&drbg);
            mbedtls_entropy_free(&entropy);
        }
    }
#ifdef _XBOX
    LeaveCriticalSection(&shared_rng_lock);
#endif
    return rng_seeded;
}

mbedtls_ctr_drbg_context *crypto_drbg(void)
{
    return &drbg;
}

void crypto_random(void *out, size_t len)
{
    crypto_rng_callback(&drbg, (unsigned char *)out, len);
}

/*
 * Creates a key and self-signed cert as malloc'd, NUL-terminated PEM strings.
 * All randomness comes from f_rng, so a deterministic generator yields the
 * identical certificate every time (PKCS#1 v1.5 signatures are deterministic;
 * the RNG passed to signing is only used for blinding).
 */
typedef int (*rng_fn)(void *, unsigned char *, size_t);

static bool generate_identity(rng_fn f_rng, void *p_rng, char **cert_pem, char **key_pem)
{
    mbedtls_pk_context key;
    mbedtls_x509write_cert crt;
    unsigned char serial[8];
    unsigned char *buf;
    bool ok = false;
    const size_t buf_size = 8192;

    *cert_pem = *key_pem = NULL;
    buf = (unsigned char *)malloc(buf_size);
    if (buf == NULL)
        return false;

    mbedtls_pk_init(&key);
    mbedtls_x509write_crt_init(&crt);

    if (mbedtls_pk_setup(&key, mbedtls_pk_info_from_type(MBEDTLS_PK_RSA)) != 0)
        goto out;
    if (mbedtls_rsa_gen_key(mbedtls_pk_rsa(key), f_rng, p_rng, 2048, 65537) != 0)
        goto out;

    if (f_rng(p_rng, serial, sizeof(serial)) != 0)
        goto out;
    serial[0] &= 0x7F;  /* keep the serial positive */

    mbedtls_x509write_crt_set_subject_key(&crt, &key);
    mbedtls_x509write_crt_set_issuer_key(&crt, &key);
    if (mbedtls_x509write_crt_set_subject_name(&crt, "CN=NVIDIA GameStream Client") != 0 ||
        mbedtls_x509write_crt_set_issuer_name(&crt, "CN=NVIDIA GameStream Client") != 0)
        goto out;
    mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
#if MBEDTLS_VERSION_MAJOR >= 3
    if (mbedtls_x509write_crt_set_serial_raw(&crt, serial, sizeof(serial)) != 0)
        goto out;
#else
    {
        mbedtls_mpi sn;
        int r;

        mbedtls_mpi_init(&sn);
        r = mbedtls_mpi_read_binary(&sn, serial, sizeof(serial));
        if (r == 0)
            r = mbedtls_x509write_crt_set_serial(&crt, &sn);
        mbedtls_mpi_free(&sn);
        if (r != 0)
            goto out;
    }
#endif
    if (mbedtls_x509write_crt_set_validity(&crt, "20240101000000", "20440101000000") != 0)
        goto out;

    if (mbedtls_x509write_crt_pem(&crt, buf, buf_size, f_rng, p_rng) != 0)
        goto out;
    *cert_pem = strdup((char *)buf);

    if (mbedtls_pk_write_key_pem(&key, buf, buf_size) != 0)
        goto out;
    *key_pem = strdup((char *)buf);

    ok = *cert_pem && *key_pem;

out:
    if (!ok) {
        free(*cert_pem);
        free(*key_pem);
        *cert_pem = *key_pem = NULL;
    }
    mbedtls_x509write_crt_free(&crt);
    mbedtls_pk_free(&key);
    memset(buf, 0, buf_size);
    free(buf);
    return ok;
}

void crypto_free_identity(struct client_identity *id)
{
    mbedtls_x509_crt_free(&id->cert);
    mbedtls_pk_free(&id->key);
    free(id->cert_pem);
    id->cert_pem = NULL;
}

#ifdef _XBOX
static bool save_new_identity(const char *cert, size_t cert_len, const char *key, size_t key_len)
{
    const char *dir = storage_dir();
    if (!dir)
        return false;
    char cert_path[128], key_path[128], cert_stage[128], key_stage[128];
    snprintf(cert_path, sizeof(cert_path), "%s\\%s", dir, CERT_FILE);
    snprintf(key_path, sizeof(key_path), "%s\\%s", dir, KEY_FILE);
    snprintf(cert_stage, sizeof(cert_stage), "%s\\%s.new", dir, CERT_FILE);
    snprintf(key_stage, sizeof(key_stage), "%s\\%s.new", dir, KEY_FILE);
    /* The XDK CRT rename fails if the destination exists. A restored file
     * can therefore never be replaced by the first-run worker. */
    bool cert_saved = storage_write(CERT_FILE ".new", cert, cert_len) &&
                      storage_write(KEY_FILE ".new", key, key_len) &&
                      rename(cert_stage, cert_path) == 0;
    bool saved = cert_saved && rename(key_stage, key_path) == 0;
    if (!saved) {
        if (cert_saved)
            remove(cert_path);
        remove(cert_stage);
        remove(key_stage);
    }
    return saved;
}
#endif

enum crypto_identity_result crypto_load_identity(struct client_identity *id, bool allow_generation)
{
    size_t cert_len = 0, key_len = 0;
    char *key_pem;
    enum crypto_identity_result result = CRYPTO_IDENTITY_FAILED;

    mbedtls_x509_crt_init(&id->cert);
    mbedtls_pk_init(&id->key);
    errno = 0;
    id->cert_pem = storage_read(CERT_FILE, &cert_len);
    bool cert_missing = !id->cert_pem && errno == ENOENT;
    errno = 0;
    key_pem = storage_read(KEY_FILE, &key_len);
    bool key_missing = !key_pem && errno == ENOENT;
    bool generated = false;
#ifdef _XBOX
    bool recover_pending=false;
    if(id->cert_pem && key_missing) {
        /* The certificate is promoted first on a clean install. A verified
         * staged key can complete that interrupted transaction. */
        key_pem=storage_read(KEY_FILE ".new",&key_len);
        recover_pending=key_pem!=NULL;
    }
#endif

    if (id->cert_pem == NULL || key_pem == NULL) {
        unsigned char seed[32];
        bool from_fuses, ok;

        /* A partial or unreadable identity may belong to a paired install. */
        if ((!cert_missing || !key_missing)
#ifndef _XBOX
            && storage_dir()
#endif
        )
            goto done;
        if (!allow_generation) {
            result = CRYPTO_IDENTITY_MISSING;
            goto done;
        }

        from_fuses = derive_console_seed(seed);
        if (from_fuses) {
            /* Same console -> same seed -> same certificate, so a pairing
             * survives reboots even without a USB stick. */
            mbedtls_hmac_drbg_context hmac;

            mbedtls_hmac_drbg_init(&hmac);
            ok = mbedtls_hmac_drbg_seed_buf(&hmac, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), seed, sizeof(seed)) == 0 &&
                 generate_identity(hmac_rng_yield, &hmac, &id->cert_pem, &key_pem);
            mbedtls_hmac_drbg_free(&hmac);
            memset(seed, 0, sizeof(seed));
        } else {
            ok = generate_identity(ctr_rng_yield, &drbg, &id->cert_pem, &key_pem);
        }
        if (!ok)
            goto done;

        cert_len = strlen(id->cert_pem);
        key_len = strlen(key_pem);
        generated = true;
    }

    /* mbedTLS needs the trailing NUL counted in PEM lengths. */
    if (mbedtls_x509_crt_parse(&id->cert, (unsigned char *)id->cert_pem, cert_len + 1) != 0 ||
#if MBEDTLS_VERSION_MAJOR >= 3
        mbedtls_pk_parse_key(&id->key, (unsigned char *)key_pem, key_len + 1, NULL, 0,
                             crypto_rng_callback, &drbg) != 0)
#else
        mbedtls_pk_parse_key(&id->key, (unsigned char *)key_pem, key_len + 1, NULL, 0) != 0)
#endif
        goto done;
#if MBEDTLS_VERSION_MAJOR >= 3
    if(mbedtls_pk_check_pair(&id->cert.pk,&id->key,crypto_rng_callback,&drbg)!=0)
#else
    if(mbedtls_pk_check_pair(&id->cert.pk,&id->key)!=0)
#endif
        goto done;
#ifdef _XBOX
    if(recover_pending) {
        const char *dir=storage_dir();
        char pending[128],target[128];
        if(!dir)goto done;
        snprintf(pending,sizeof(pending),"%s\\%s.new",dir,KEY_FILE);
        snprintf(target,sizeof(target),"%s\\%s",dir,KEY_FILE);
        if(rename(pending,target)!=0)goto done;
    }
#endif
    if (generated) {
#ifdef _XBOX
        if (!save_new_identity(id->cert_pem, cert_len, key_pem, key_len))
            goto done;
#else
        /* Keep the fuse-derived identity usable on libxenon without USB. */
        storage_write(CERT_FILE, id->cert_pem, cert_len);
        storage_write(KEY_FILE, key_pem, key_len);
#endif
    }
    result = generated ? CRYPTO_IDENTITY_GENERATED : CRYPTO_IDENTITY_LOADED;

done:
    if (key_pem) {
        memset(key_pem, 0, key_len);
        free(key_pem);
    }
    if (result != CRYPTO_IDENTITY_LOADED && result != CRYPTO_IDENTITY_GENERATED)
        crypto_free_identity(id);
    return result;
}
