// provider_cfg - cista logika konfigurace prepisoveho providera (bez ESP-IDF,
// host test): vyber providera, validace URL/modelu, stavba endpointu a
// multipart hlavicky pro OpenAI-kompatibilni API.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    PROVIDER_KIND_INKSCRIPTIO = 0,   // async job API (upload -> job_id -> poll)
    PROVIDER_KIND_OPENAI,            // sync POST /v1/audio/transcriptions -> {"text": ...}
} provider_kind_t;

#define PROVIDER_MODEL_MAX        63
// OpenAI project keys have about 160 characters. "token=" and the value must fit
// into one line of server.txt (SERVER_LINE_MAX).
#define PROVIDER_TOKEN_MAX        239
#define PROVIDER_TIMEOUT_DEFAULT  600
#define PROVIDER_TIMEOUT_MIN      30
#define PROVIDER_TIMEOUT_MAX      3600

// "" nebo "inkscriptio" -> INKSCRIPTIO, "openai" -> OPENAI. Cokoli jineho =
// false (nezname jmeno NESMI tise poslat nahravku jinam, nez uzivatel chtel).
bool provider_kind_parse(const char *s, provider_kind_t *out);

// 1-63 znaku z [A-Za-z0-9._:/-] (bezpecne do multipart textoveho pole).
bool provider_model_valid(const char *s);

// Model used when server.txt has no model=: "gpt-transcribe" for api.openai.com
// (OpenAI shuts whisper-1 down on 2027-02-26), "whisper-1" for any other server.
const char *provider_default_model(const char *url);

// Cele cislo 30-3600 (sekundy), zadne jine znaky.
bool provider_timeout_parse(const char *s, int *out);

// Presne "yes" / "no".
bool provider_yesno_parse(const char *s, bool *out);

// URL serveru: schema http:// nebo https://, neprazdny host, zadne '@'
// (userinfo), '#', '?', mezery ani ridici znaky. http je povolene jen kdyz
// allow_http == true.
bool provider_url_valid(const char *url, bool allow_http);

// Endpoint pro OpenAI-kompatibilni prepis: kdyz url nema cestu (jen
// schema://host[:port][/]), pripoji se "/v1/audio/transcriptions"; jinak se
// url bere jako uplny endpoint (koncove '/' se odstrani). Vraci delku, -1
// kdyz se nevejde nebo url neni platne (kontroluje se s allow_http = true).
int provider_endpoint(const char *url, char *out, size_t cap);

// Replaces a blank device name with "go-" and the last two bytes of the chip's
// MAC address. The server recognises a repeated upload only when the name is set.
void provider_device_name(char *name, size_t cap, const uint8_t mac[6]);

// Head of the multipart body before the WAV data: model, language (left out when
// empty), response_format=json and the header of the "file" part. gpt-transcribe
// gets the language as "languages[]", other models as "language"; the API does not
// allow both. Returns the length, or -1 when it does not fit or the input is invalid
// (model/language/boundary).
int provider_multipart_head(const char *boundary, const char *model, const char *language,
                            char *out, size_t cap);
