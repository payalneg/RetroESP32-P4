#include "http_upload.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <errno.h>
#include <unistd.h>
#include <strings.h>

#include "esp_log.h"
#include "esp_http_server.h"

static const char *TAG = "http_upload";
static httpd_handle_t s_server;

#define SD_ROOT   "/sd"
#define DEFAULT_DIR "/sd/roms"
#define CHUNK     2048

/* ── Small helpers ─────────────────────────────────────────────── */

static void url_decode(char *dst, size_t dst_max, const char *src)
{
    size_t o = 0;
    for (size_t i = 0; src[i] && o + 1 < dst_max; i++) {
        if (src[i] == '+') { dst[o++] = ' '; continue; }
        if (src[i] == '%' && src[i+1] && src[i+2]) {
            char h[3] = { src[i+1], src[i+2], 0 };
            dst[o++] = (char)strtol(h, NULL, 16);
            i += 2;
            continue;
        }
        dst[o++] = src[i];
    }
    dst[o] = 0;
}

static void html_escape(char *dst, size_t dst_max, const char *src)
{
    size_t o = 0;
    for (size_t i = 0; src[i] && o + 8 < dst_max; i++) {
        switch (src[i]) {
            case '<': memcpy(dst + o, "&lt;",   4); o += 4; break;
            case '>': memcpy(dst + o, "&gt;",   4); o += 4; break;
            case '&': memcpy(dst + o, "&amp;",  5); o += 5; break;
            case '"': memcpy(dst + o, "&quot;", 6); o += 6; break;
            default:  dst[o++] = src[i];
        }
    }
    dst[o] = 0;
}

static bool path_is_safe(const char *path)
{
    if (!path || path[0] != '/') return false;
    if (strncmp(path, SD_ROOT, strlen(SD_ROOT)) != 0) return false;
    if (strstr(path, "/..")) return false;
    return true;
}

static void mkdir_p(const char *path)
{
    char buf[256];
    strncpy(buf, path, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;
    for (char *p = buf + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(buf, 0755);
            *p = '/';
        }
    }
    mkdir(buf, 0755);
}

/* Extract a named form field from the query string. */
static bool query_get(httpd_req_t *req, const char *key, char *out, size_t out_max)
{
    size_t qlen = httpd_req_get_url_query_len(req);
    if (qlen == 0) return false;
    char *q = malloc(qlen + 1);
    if (!q) return false;
    if (httpd_req_get_url_query_str(req, q, qlen + 1) != ESP_OK) { free(q); return false; }
    char raw[256] = {0};
    esp_err_t r = httpd_query_key_value(q, key, raw, sizeof(raw));
    free(q);
    if (r != ESP_OK) return false;
    url_decode(out, out_max, raw);
    return true;
}

/* ── GET / — listing + upload form ─────────────────────────────── */

static void send_header(httpd_req_t *req, const char *cur_dir)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr_chunk(req,
        "<!doctype html><html><head><meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
        "<title>RetroESP32 Upload</title>"
        "<style>"
        "body{font-family:system-ui,sans-serif;margin:0;padding:16px;background:#111;color:#eee}"
        "h1{margin:0 0 16px 0;font-size:1.2em}"
        "form{background:#222;padding:12px;border-radius:8px;margin-bottom:16px}"
        "input,select,button{font-size:1em;padding:6px;margin:4px 0;background:#333;color:#eee;"
        "border:1px solid #555;border-radius:4px}"
        "input[type=text]{width:100%;box-sizing:border-box}"
        "button{background:#3a6;border-color:#3a6;cursor:pointer;padding:8px 16px}"
        "table{width:100%;border-collapse:collapse}"
        "th,td{padding:6px 8px;text-align:left;border-bottom:1px solid #333}"
        "a{color:#8cf;text-decoration:none}"
        "a:hover{text-decoration:underline}"
        ".dir{color:#ffa}"
        ".del{color:#f66;margin-left:8px}"
        ".crumbs a{margin-right:4px}"
        "</style></head><body>");

    char esc[256];
    html_escape(esc, sizeof(esc), cur_dir);
    httpd_resp_sendstr_chunk(req, "<h1>RetroESP32 File Upload</h1>");

    /* Upload form */
    httpd_resp_sendstr_chunk(req,
        "<form method=\"POST\" action=\"/upload\" enctype=\"multipart/form-data\">"
        "<label>Target directory:<br>"
        "<input type=\"text\" name=\"dir\" value=\"");
    httpd_resp_sendstr_chunk(req, esc);
    httpd_resp_sendstr_chunk(req,
        "\"></label>"
        "<br><label>File:<br><input type=\"file\" name=\"file\" required></label>"
        "<br><button type=\"submit\">Upload</button>"
        "</form>");

    /* Breadcrumbs */
    httpd_resp_sendstr_chunk(req, "<div class=\"crumbs\"><b>Path:</b> ");
    char accum[256] = "";
    httpd_resp_sendstr_chunk(req, "<a href=\"/?dir=/sd\">/sd</a> / ");
    const char *p = cur_dir + strlen("/sd");
    if (*p == '/') p++;
    while (*p) {
        const char *slash = strchr(p, '/');
        size_t seg_len = slash ? (size_t)(slash - p) : strlen(p);
        if (seg_len == 0) { if (!slash) break; p = slash + 1; continue; }
        char seg[64];
        size_t copy = seg_len < sizeof(seg) - 1 ? seg_len : sizeof(seg) - 1;
        memcpy(seg, p, copy); seg[copy] = 0;
        size_t al = strlen(accum);
        snprintf(accum + al, sizeof(accum) - al, "/%s", seg);
        char seg_esc[64]; html_escape(seg_esc, sizeof(seg_esc), seg);
        httpd_resp_sendstr_chunk(req, "<a href=\"/?dir=/sd");
        httpd_resp_sendstr_chunk(req, accum);
        httpd_resp_sendstr_chunk(req, "\">");
        httpd_resp_sendstr_chunk(req, seg_esc);
        httpd_resp_sendstr_chunk(req, "</a> / ");
        if (!slash) break;
        p = slash + 1;
    }
    httpd_resp_sendstr_chunk(req, "</div>");
}

static void send_footer(httpd_req_t *req)
{
    httpd_resp_sendstr_chunk(req, "</body></html>");
    httpd_resp_sendstr_chunk(req, NULL);
}

static esp_err_t get_root_handler(httpd_req_t *req)
{
    char cur[256];
    if (!query_get(req, "dir", cur, sizeof(cur)) || !path_is_safe(cur))
        strcpy(cur, DEFAULT_DIR);

    mkdir_p(cur);

    send_header(req, cur);

    DIR *d = opendir(cur);
    if (!d) {
        httpd_resp_sendstr_chunk(req, "<p>Cannot open directory.</p>");
        send_footer(req);
        return ESP_OK;
    }

    httpd_resp_sendstr_chunk(req,
        "<table><tr><th>Name</th><th>Size</th><th></th></tr>");

    /* Parent link */
    if (strcmp(cur, "/sd") != 0) {
        char parent[256];
        strncpy(parent, cur, sizeof(parent) - 1);
        parent[sizeof(parent) - 1] = 0;
        char *last = strrchr(parent, '/');
        if (last && last != parent) *last = 0;
        if (parent[0] == 0) strcpy(parent, "/sd");
        httpd_resp_sendstr_chunk(req, "<tr><td class=\"dir\"><a href=\"/?dir=");
        httpd_resp_sendstr_chunk(req, parent);
        httpd_resp_sendstr_chunk(req, "\">..</a></td><td></td><td></td></tr>");
    }

    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char full[320];
        snprintf(full, sizeof(full), "%s/%s", cur, e->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;

        char name_esc[512]; html_escape(name_esc, sizeof(name_esc), e->d_name);

        if (S_ISDIR(st.st_mode)) {
            httpd_resp_sendstr_chunk(req, "<tr><td class=\"dir\"><a href=\"/?dir=");
            httpd_resp_sendstr_chunk(req, full);
            httpd_resp_sendstr_chunk(req, "\">");
            httpd_resp_sendstr_chunk(req, name_esc);
            httpd_resp_sendstr_chunk(req, "/</a></td><td></td><td>"
                "<a class=\"del\" href=\"/delete?path=");
            httpd_resp_sendstr_chunk(req, full);
            httpd_resp_sendstr_chunk(req,
                "\" onclick=\"return confirm('Delete folder and ALL contents?')\">delete</a>"
                "</td></tr>");
        } else {
            char size_buf[32];
            if (st.st_size < 1024)           snprintf(size_buf, sizeof(size_buf), "%ld B", (long)st.st_size);
            else if (st.st_size < 1024*1024) snprintf(size_buf, sizeof(size_buf), "%.1f KB", st.st_size / 1024.0);
            else                              snprintf(size_buf, sizeof(size_buf), "%.1f MB", st.st_size / (1024.0*1024));

            httpd_resp_sendstr_chunk(req, "<tr><td>");
            httpd_resp_sendstr_chunk(req, name_esc);
            httpd_resp_sendstr_chunk(req, "</td><td>");
            httpd_resp_sendstr_chunk(req, size_buf);
            httpd_resp_sendstr_chunk(req, "</td><td>"
                "<a class=\"del\" href=\"/delete?path=");
            httpd_resp_sendstr_chunk(req, full);
            httpd_resp_sendstr_chunk(req, "\" onclick=\"return confirm('Delete?')\">delete</a>"
                "</td></tr>");
        }
    }
    closedir(d);
    httpd_resp_sendstr_chunk(req, "</table>");
    send_footer(req);
    return ESP_OK;
}

/* ── POST /upload — multipart parser (single file field, limited) ─ */

struct upload_ctx {
    httpd_req_t *req;
    char        *buf;
    size_t       buf_fill;
    size_t       buf_size;
    const char  *boundary;
    size_t       boundary_len;
    FILE        *fp;
    char         target_path[320];
    bool         parsed_headers;
    size_t       total_written;
    char         dir[256];
    bool         saw_dir_field;
};

/* Refill buf from the request body up to buf_size. Returns bytes read (may be 0 on EOF). */
static int refill(httpd_req_t *req, char *buf, size_t *fill, size_t capacity)
{
    if (*fill >= capacity) return 0;
    int n = httpd_req_recv(req, buf + *fill, capacity - *fill);
    if (n <= 0) return n;
    *fill += n;
    return n;
}

/* Find the first occurrence of boundary in buf[0..fill), return offset or -1. */
static int find_boundary(const char *buf, size_t fill, const char *b, size_t bl)
{
    if (fill < bl) return -1;
    for (size_t i = 0; i + bl <= fill; i++) {
        if (buf[i] == b[0] && memcmp(buf + i, b, bl) == 0) return (int)i;
    }
    return -1;
}

static esp_err_t respond_text(httpd_req_t *req, int status_code, const char *body)
{
    const char *status = (status_code == 200) ? "200 OK" :
                         (status_code == 400) ? "400 Bad Request" :
                         (status_code == 500) ? "500 Internal Server Error" : "500 Error";
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr(req, body);
    return ESP_OK;
}

static esp_err_t post_upload_handler(httpd_req_t *req)
{
    /* Parse Content-Type for boundary. */
    size_t ct_len = httpd_req_get_hdr_value_len(req, "Content-Type");
    if (ct_len == 0 || ct_len > 256) {
        return respond_text(req, 400, "Missing Content-Type");
    }
    char ct[257];
    httpd_req_get_hdr_value_str(req, "Content-Type", ct, sizeof(ct));
    const char *bp = strstr(ct, "boundary=");
    if (!bp) return respond_text(req, 400, "No multipart boundary");
    bp += strlen("boundary=");

    char boundary[96];
    snprintf(boundary, sizeof(boundary), "--%s", bp);
    size_t bl = strlen(boundary);

    /* Streaming parser: read chunks, find boundaries, extract fields. */
    char *buf = malloc(CHUNK * 2);
    if (!buf) return respond_text(req, 500, "OOM");
    size_t fill = 0;

    char cur_field[32] = "";
    char cur_filename[128] = "";
    FILE *fp = NULL;
    char target_path[320] = "";
    char dir[256] = DEFAULT_DIR;
    size_t total_written = 0;
    bool in_part_body = false;
    bool done = false;
    esp_err_t rc = ESP_OK;

    while (!done) {
        int n = refill(req, buf, &fill, CHUNK * 2);
        if (n < 0) { rc = ESP_FAIL; break; }
        if (fill == 0) break;

        if (!in_part_body) {
            /* Look for the next boundary, then parse headers that follow. */
            int b = find_boundary(buf, fill, boundary, bl);
            if (b < 0) {
                /* Keep tail for next refill. */
                if (fill > bl) {
                    memmove(buf, buf + fill - bl, bl);
                    fill = bl;
                }
                continue;
            }
            /* Skip boundary + CRLF. */
            size_t hstart = b + bl;
            /* End-of-body marker "--" */
            if (hstart + 2 <= fill && buf[hstart] == '-' && buf[hstart+1] == '-') {
                done = true; break;
            }
            if (hstart + 2 > fill) {  /* need more */
                memmove(buf, buf + b, fill - b);
                fill -= b;
                continue;
            }
            if (buf[hstart] == '\r') hstart++;
            if (buf[hstart] == '\n') hstart++;

            /* Parse headers until blank line. */
            char *headers = buf + hstart;
            char *blank = strstr(headers, "\r\n\r\n");
            if (!blank) {
                /* Not enough data yet — keep everything from boundary. */
                memmove(buf, buf + b, fill - b);
                fill -= b;
                continue;
            }
            *blank = 0;
            cur_field[0] = 0;
            cur_filename[0] = 0;
            char *disp = strcasestr(headers, "Content-Disposition:");
            if (disp) {
                char *namep = strstr(disp, "name=\"");
                if (namep) {
                    namep += 6;
                    char *end = strchr(namep, '"');
                    if (end) {
                        size_t ln = end - namep;
                        if (ln >= sizeof(cur_field)) ln = sizeof(cur_field) - 1;
                        memcpy(cur_field, namep, ln); cur_field[ln] = 0;
                    }
                }
                char *filep = strstr(disp, "filename=\"");
                if (filep) {
                    filep += 10;
                    char *end = strchr(filep, '"');
                    if (end) {
                        size_t ln = end - filep;
                        if (ln >= sizeof(cur_filename)) ln = sizeof(cur_filename) - 1;
                        memcpy(cur_filename, filep, ln); cur_filename[ln] = 0;
                        /* strip any path components */
                        char *bn = strrchr(cur_filename, '/');
                        if (bn) memmove(cur_filename, bn + 1, strlen(bn + 1) + 1);
                        bn = strrchr(cur_filename, '\\');
                        if (bn) memmove(cur_filename, bn + 1, strlen(bn + 1) + 1);
                    }
                }
            }
            in_part_body = true;
            *blank = '\r';
            size_t body_start = (blank - buf) + 4;
            /* Shift remaining data (body so far) to the front. */
            size_t rest = fill - body_start;
            memmove(buf, buf + body_start, rest);
            fill = rest;

            if (strcmp(cur_field, "dir") == 0) {
                /* Reset before accumulating — the form's `dir` field
                 * replaces DEFAULT_DIR, it must not append to it. */
                dir[0] = 0;
            } else if (strcmp(cur_field, "file") == 0) {
                if (!cur_filename[0]) { rc = ESP_FAIL; respond_text(req, 400, "No filename"); goto done_clean; }
                mkdir_p(dir);
                snprintf(target_path, sizeof(target_path), "%s/%s", dir, cur_filename);
                if (!path_is_safe(target_path)) {
                    rc = ESP_FAIL; respond_text(req, 400, "Unsafe path"); goto done_clean;
                }
                fp = fopen(target_path, "wb");
                if (!fp) {
                    rc = ESP_FAIL;
                    respond_text(req, 500, "Cannot open target file");
                    goto done_clean;
                }
                total_written = 0;
            }
        }

        if (in_part_body) {
            /* Write body bytes up to next boundary. */
            int b = find_boundary(buf, fill, boundary, bl);
            size_t safe;
            if (b >= 0) {
                safe = (size_t)b;
                if (safe >= 2) safe -= 2;  /* drop trailing CRLF before boundary */
            } else {
                /* Keep last `bl` bytes around in case they are the start of a boundary. */
                safe = (fill > bl) ? fill - bl : 0;
            }
            if (safe > 0) {
                if (strcmp(cur_field, "file") == 0 && fp) {
                    size_t w = fwrite(buf, 1, safe, fp);
                    if (w != safe) { rc = ESP_FAIL; respond_text(req, 500, "Write failed"); goto done_clean; }
                    total_written += safe;
                } else if (strcmp(cur_field, "dir") == 0) {
                    size_t have = strlen(dir);
                    if (have + safe < sizeof(dir)) {
                        memcpy(dir + have, buf, safe);
                        dir[have + safe] = 0;
                    }
                }
            }
            if (b >= 0) {
                if (fp) { fclose(fp); fp = NULL; }
                /* Reset field state, drop consumed bytes. */
                in_part_body = false;
                size_t consumed = (size_t)b;
                memmove(buf, buf + consumed, fill - consumed);
                fill -= consumed;
            } else {
                /* Consume safe bytes, keep the tail. */
                memmove(buf, buf + safe, fill - safe);
                fill -= safe;
            }
        }
    }

done_clean:
    if (fp) fclose(fp);
    free(buf);

    if (rc != ESP_OK) {
        if (target_path[0]) unlink(target_path);
        return ESP_OK;
    }

    /* Success response — redirect back to the uploaded directory. */
    char redirect[512];
    const char *td = strrchr(target_path, '/');
    char dir_only[320];
    if (td) {
        size_t ln = td - target_path;
        if (ln >= sizeof(dir_only)) ln = sizeof(dir_only) - 1;
        memcpy(dir_only, target_path, ln); dir_only[ln] = 0;
    } else {
        strcpy(dir_only, DEFAULT_DIR);
    }
    snprintf(redirect, sizeof(redirect),
             "<html><head><meta http-equiv=\"refresh\" content=\"0;url=/?dir=%s\"></head>"
             "<body>Uploaded %u bytes to %s. <a href=\"/?dir=%s\">Back</a></body></html>",
             dir_only, (unsigned)total_written, target_path, dir_only);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr(req, redirect);
    ESP_LOGI(TAG, "Uploaded %u bytes to %s", (unsigned)total_written, target_path);
    return ESP_OK;
}

/* ── GET /delete ───────────────────────────────────────────────── */

/* rm -rf for a path inside /sd. Works in-place using a reusable buffer.
 * Returns 0 on success, -1 on any failure. */
static int rm_rf(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        ESP_LOGW(TAG, "stat(%s): %d", path, errno);
        return -1;
    }
    if (!S_ISDIR(st.st_mode)) {
        if (unlink(path) != 0) {
            ESP_LOGW(TAG, "unlink(%s): %d", path, errno);
            return -1;
        }
        return 0;
    }
    DIR *d = opendir(path);
    if (!d) {
        ESP_LOGW(TAG, "opendir(%s): %d", path, errno);
        return -1;
    }
    struct dirent *e;
    int rc = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' &&
            (e->d_name[1] == 0 ||
             (e->d_name[1] == '.' && e->d_name[2] == 0))) continue;
        char child[512];
        snprintf(child, sizeof(child), "%s/%s", path, e->d_name);
        if (rm_rf(child) != 0) rc = -1;
    }
    closedir(d);
    if (rmdir(path) != 0) {
        ESP_LOGW(TAG, "rmdir(%s): %d", path, errno);
        return -1;
    }
    return rc;
}

static esp_err_t get_delete_handler(httpd_req_t *req)
{
    char path[320];
    if (!query_get(req, "path", path, sizeof(path)) || !path_is_safe(path)) {
        return respond_text(req, 400, "bad path");
    }
    /* Belt-and-braces: never allow deletion of /sd itself. */
    if (strcmp(path, "/sd") == 0 || strcmp(path, "/sd/") == 0) {
        return respond_text(req, 400, "refusing to delete /sd root");
    }
    if (rm_rf(path) != 0) {
        return respond_text(req, 500, "delete failed");
    }
    char *last = strrchr(path, '/');
    if (last && last != path) *last = 0;
    else strcpy(path, "/sd");
    char redirect[384];
    snprintf(redirect, sizeof(redirect),
             "<html><head><meta http-equiv=\"refresh\" content=\"0;url=/?dir=%s\"></head></html>", path);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr(req, redirect);
    return ESP_OK;
}

/* ── Lifecycle ─────────────────────────────────────────────────── */

esp_err_t http_upload_start(void)
{
    if (s_server) return ESP_OK;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 8;
    cfg.recv_wait_timeout = 30;
    cfg.send_wait_timeout = 30;
    cfg.stack_size = 8192;
    cfg.uri_match_fn = httpd_uri_match_wildcard;

    esp_err_t r = httpd_start(&s_server, &cfg);
    if (r != ESP_OK) return r;

    httpd_uri_t u_root   = { .uri = "/",        .method = HTTP_GET,  .handler = get_root_handler };
    httpd_uri_t u_upload = { .uri = "/upload",  .method = HTTP_POST, .handler = post_upload_handler };
    httpd_uri_t u_del    = { .uri = "/delete",  .method = HTTP_GET,  .handler = get_delete_handler };
    httpd_register_uri_handler(s_server, &u_root);
    httpd_register_uri_handler(s_server, &u_upload);
    httpd_register_uri_handler(s_server, &u_del);

    ESP_LOGI(TAG, "HTTP upload server started on port %d", cfg.server_port);
    return ESP_OK;
}

void http_upload_stop(void)
{
    if (s_server) {
        httpd_stop(s_server);
        s_server = NULL;
        ESP_LOGI(TAG, "HTTP upload server stopped");
    }
}

bool http_upload_is_running(void) { return s_server != NULL; }
