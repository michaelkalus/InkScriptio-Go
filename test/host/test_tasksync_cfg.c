#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "tasksync_cfg.h"
#include "fnv1a.h"

int main(void)
{
    // FNV-1a znamy vektor + NULL + rozlisi zmenu
    assert(fsutil_fnv1a_str(NULL) == 2166136261u);
    assert(fsutil_fnv1a_str("") == 2166136261u);
    // "a" = 0xe40c292c dle FNV-1a 32-bit reference
    assert(fsutil_fnv1a_str("a") == 0xe40c292cu);
    assert(fsutil_fnv1a_str("a") != fsutil_fnv1a_str("b"));

    const char *ok =
        "# komentar\n"
        "  provider = redmine  \n"          // whitespace kolem klice/hodnoty
        "url=https://redmine.example.cz\n"
        "api_key=secret123\n"
        "project_id=5\n"
        "tracker_id=2\n"
        "custom_field_id=12\n"
        "unknown_key=xyz\n"                 // nezname -> ignorovat
        "sync=auto\n";
    tasksync_cfg_t c; char err[128];
    assert(tasksync_cfg_parse(ok, &c, err, sizeof(err)) == 0);
    assert(c.valid == 1);
    assert(strcmp(c.provider, "redmine") == 0);
    assert(strcmp(c.url, "https://redmine.example.cz") == 0);
    assert(c.project_id == 5 && c.tracker_id == 2 && c.custom_field_id == 12);
    assert(c.sync_auto == 1);

    // task_fp se meni pri zmene KAZDEHO pole zahrnuteho ve fp
    uint32_t base = tasksync_cfg_fp(&c);
    tasksync_cfg_t v;
    v = c; strcpy(v.provider, "webhook"); assert(tasksync_cfg_fp(&v) != base);
    v = c; strcpy(v.url, "https://other.cz"); assert(tasksync_cfg_fp(&v) != base);
    v = c; strcpy(v.api_key, "other"); assert(tasksync_cfg_fp(&v) != base);
    v = c; v.project_id = 6; assert(tasksync_cfg_fp(&v) != base);
    v = c; v.tracker_id = 3; assert(tasksync_cfg_fp(&v) != base);
    v = c; v.custom_field_id = 13; assert(tasksync_cfg_fp(&v) != base);
    v = c; v.sync_auto = 0; assert(tasksync_cfg_fp(&v) != base);

    // dup klic -> posledni vyhrava
    const char *dup = "provider=redmine\nurl=https://a.cz\nurl=https://b.cz\napi_key=k\nproject_id=1\n";
    assert(tasksync_cfg_parse(dup, &c, err, sizeof(err)) == 0);
    assert(strcmp(c.url, "https://b.cz") == 0);

    // reject http:// (ne https)
    const char *bad = "provider=redmine\nurl=http://x.cz\napi_key=k\nproject_id=1\n";
    assert(tasksync_cfg_parse(bad, &c, err, sizeof(err)) == -1);
    // chybejici povinne (api_key)
    assert(tasksync_cfg_parse("provider=redmine\nurl=https://x.cz\nproject_id=1\n", &c, err, sizeof(err)) == -1);
    // necislo project_id
    assert(tasksync_cfg_parse("provider=redmine\nurl=https://x.cz\napi_key=k\nproject_id=abc\n", &c, err, sizeof(err)) == -1);
    // zaporne project_id
    assert(tasksync_cfg_parse("provider=redmine\nurl=https://x.cz\napi_key=k\nproject_id=-1\n", &c, err, sizeof(err)) == -1);
    // neplatny sync
    assert(tasksync_cfg_parse("provider=redmine\nurl=https://x.cz\napi_key=k\nproject_id=1\nsync=nesmysl\n", &c, err, sizeof(err)) == -1);
    // sync=manual OK
    assert(tasksync_cfg_parse("provider=redmine\nurl=https://x.cz\napi_key=k\nproject_id=1\nsync=manual\n", &c, err, sizeof(err)) == 0 && c.sync_auto == 0);

    printf("tasksync_cfg: all asserts passed\n");
    return 0;
}
