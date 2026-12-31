// Host test ciste logiky konfigurace providera (provider_cfg).
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "provider_cfg.h"

static void test_device_name(void)
{
    const uint8_t mac[6] = {0x10, 0x20, 0x30, 0x40, 0x0A, 0xF7};
    char id[32];
    strcpy(id, "noter-01");
    provider_device_name(id, sizeof(id), mac);
    assert(strcmp(id, "noter-01") == 0);
    // Without a name the server cannot recognise a repeated upload.
    const char *blank[] = {"", " ", " \t "};
    for (size_t i = 0; i < sizeof(blank) / sizeof(blank[0]); i++) {
        strcpy(id, blank[i]);
        provider_device_name(id, sizeof(id), mac);
        assert(strcmp(id, "go-0af7") == 0);
    }
}

static void test_default_model(void)
{
    const char *openai[] = {"https://api.openai.com", "https://API.OpenAI.com/",
                            "https://api.openai.com:443",
                            "https://api.openai.com/v1/audio/transcriptions"};
    for (size_t i = 0; i < sizeof(openai) / sizeof(openai[0]); i++) {
        assert(strcmp(provider_default_model(openai[i]), "gpt-transcribe") == 0);
    }
    // Own servers keep the name they have always been sent.
    const char *other[] = {"http://192.168.1.20:8000", "https://api.openai.com.example.org",
                           "https://proxy.example.org/api.openai.com", "", NULL};
    for (size_t i = 0; i < sizeof(other) / sizeof(other[0]); i++) {
        assert(strcmp(provider_default_model(other[i]), "whisper-1") == 0);
    }
}

static void test_language_field(void)
{
    char h[512];
    const char *list[] = {"gpt-transcribe", "gpt-transcribe-2026-08-26"};
    for (size_t i = 0; i < sizeof(list) / sizeof(list[0]); i++) {
        assert(provider_multipart_head("BOUND", list[i], "cs", h, sizeof(h)) > 0);
        assert(strstr(h, "name=\"languages[]\"\r\n\r\ncs\r\n") != NULL);
        assert(strstr(h, "name=\"language\"") == NULL);   // never both
    }
    const char *single[] = {"whisper-1", "gpt-4o-transcribe", "gpt-transcribed", "my/gpt-transcribe"};
    for (size_t i = 0; i < sizeof(single) / sizeof(single[0]); i++) {
        assert(provider_multipart_head("BOUND", single[i], "cs", h, sizeof(h)) > 0);
        assert(strstr(h, "name=\"language\"\r\n\r\ncs\r\n") != NULL);
        assert(strstr(h, "languages") == NULL);
    }
    assert(provider_multipart_head("BOUND", "gpt-transcribe", "", h, sizeof(h)) > 0);
    assert(strstr(h, "language") == NULL);
}

int main(void)
{
    test_device_name();
    test_default_model();
    test_language_field();
    provider_kind_t k = PROVIDER_KIND_OPENAI;
    assert(provider_kind_parse("", &k) && k == PROVIDER_KIND_INKSCRIPTIO);
    assert(provider_kind_parse("inkscriptio", &k) && k == PROVIDER_KIND_INKSCRIPTIO);
    assert(provider_kind_parse("openai", &k) && k == PROVIDER_KIND_OPENAI);
    // nezname / preklep / komentar za hodnotou = chyba, ne tichy default
    assert(!provider_kind_parse("OpenAI", &k) && !provider_kind_parse("openai ", &k) &&
           !provider_kind_parse("openai # lokalni", &k) && !provider_kind_parse("custom", &k) &&
           !provider_kind_parse(NULL, &k));

    assert(provider_model_valid("whisper-1") && provider_model_valid("Systran/faster-whisper-large-v3") &&
           provider_model_valid("gpt-4o:x_1.5") && provider_model_valid("a"));
    assert(!provider_model_valid("") && !provider_model_valid("a b") && !provider_model_valid("a\r\nb") &&
           !provider_model_valid("a\"b") && !provider_model_valid(NULL));
    char longm[80];
    memset(longm, 'm', sizeof(longm));
    longm[63] = '\0'; assert(provider_model_valid(longm));
    longm[63] = 'm'; longm[64] = '\0'; assert(!provider_model_valid(longm));

    int t = 0;
    assert(provider_timeout_parse("30", &t) && t == 30);
    assert(provider_timeout_parse("3600", &t) && t == 3600);
    assert(!provider_timeout_parse("29", &t) && !provider_timeout_parse("3601", &t) &&
           !provider_timeout_parse("", &t) && !provider_timeout_parse("60s", &t) &&
           !provider_timeout_parse("-60", &t) && !provider_timeout_parse("999999999999", &t));
    bool b = false;
    assert(provider_yesno_parse("yes", &b) && b && provider_yesno_parse("no", &b) && !b);
    assert(!provider_yesno_parse("1", &b) && !provider_yesno_parse("YES", &b) &&
           !provider_yesno_parse("yes ", &b));

    // URL
    assert(provider_url_valid("https://ink.example.cz", false));
    assert(!provider_url_valid("http://192.168.1.10:8000", false));
    assert(provider_url_valid("http://192.168.1.10:8000", true));
    assert(!provider_url_valid("ftp://x", true) && !provider_url_valid("https://", true) &&
           !provider_url_valid("https:///v1", true) && !provider_url_valid("https://:80", true));
    assert(!provider_url_valid("https://user:pw@host", true));      // userinfo
    assert(!provider_url_valid("https://host/path?x=1", true));     // query
    assert(!provider_url_valid("https://host/#f", true));
    assert(!provider_url_valid("https://host/a b", true) && !provider_url_valid("https://host\r\nX: y", true));
    assert(!provider_url_valid(NULL, true));

    // endpoint
    char e[72];
    assert(provider_endpoint("http://10.0.0.5:8000", e, sizeof(e)) == 44 &&
           strcmp(e, "http://10.0.0.5:8000/v1/audio/transcriptions") == 0);
    assert(provider_endpoint("http://10.0.0.5:8000/", e, sizeof(e)) > 0 &&
           strcmp(e, "http://10.0.0.5:8000/v1/audio/transcriptions") == 0);
    assert(provider_endpoint("http://10.0.0.5:8080/inference", e, sizeof(e)) > 0 &&
           strcmp(e, "http://10.0.0.5:8080/inference") == 0);
    assert(provider_endpoint("https://h/proxy/v1/audio/transcriptions/", e, sizeof(e)) > 0 &&
           strcmp(e, "https://h/proxy/v1/audio/transcriptions") == 0);
    assert(provider_endpoint("https://user@h", e, sizeof(e)) == -1);
    char small[30];
    assert(provider_endpoint("http://10.0.0.5:8000", small, sizeof(small)) == -1 && small[0] == '\0');

    // multipart hlavicka
    char h[512];
    int n = provider_multipart_head("BOUND", "whisper-1", "cs", h, sizeof(h));
    assert(n > 0 && (size_t)n == strlen(h));
    assert(strstr(h, "--BOUND\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\nwhisper-1\r\n") == h);
    assert(strstr(h, "name=\"language\"\r\n\r\ncs\r\n") != NULL);
    assert(strstr(h, "name=\"response_format\"\r\n\r\njson\r\n") != NULL);
    const char *tail = "name=\"file\"; filename=\"recording.wav\"\r\nContent-Type: audio/wav\r\n\r\n";
    assert(strcmp(h + n - strlen(tail), tail) == 0);
    // bez jazyka se pole vynecha
    n = provider_multipart_head("BOUND", "whisper-1", "", h, sizeof(h));
    assert(n > 0 && strstr(h, "language") == NULL);
    // neplatny vstup / maly buffer
    assert(provider_multipart_head("BOUND", "bad model", "cs", h, sizeof(h)) == -1);
    assert(provider_multipart_head("BOUND", "m", "c\r\ns", h, sizeof(h)) == -1);
    assert(provider_multipart_head("BO UND", "m", "cs", h, sizeof(h)) == -1);
    assert(provider_multipart_head("BOUND", "whisper-1", "cs", h, 100) == -1 && h[0] == '\0');
    printf("test_provider_cfg OK\n");
    return 0;
}
