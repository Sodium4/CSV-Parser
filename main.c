// Usage: {program} input.csv output.json

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <errno.h>
#include <unistd.h>

#define INITIAL_BUF 128

typedef enum {
    S_START,
    S_IN_FIELD,
    S_IN_QUOTED,
    S_IN_QUOTED_QUOTE
} State;

// append one character to a dynamic buffer (resizes by doubling)
static int append_char(char **buf, size_t *len, size_t *cap, char c) {
    if (*len + 1 >= *cap) {
        size_t newcap = (*cap == 0) ? INITIAL_BUF : (*cap * 2);
        char *tmp = realloc(*buf, newcap);
        if (!tmp) return -1;
        *buf = tmp;
        *cap = newcap;
    }
    (*buf)[(*len)++] = c;
    (*buf)[*len] = '\0';
    return 0;
}

// parse a single CSV field from fp
// returns:
//   newly malloc'd string on success
//   ULL on EOF
// sets end_of_record = true if this field ended the record
// sets error = true if read error or memory failure
static char *parse_csv_field(FILE *fp, bool *end_of_record, bool *error) {
    *end_of_record = false;
    *error = false;
    State state = S_START;
    char *buf = NULL;
    size_t len = 0, cap = 0;
    int c;

    while ((c = fgetc(fp)) != EOF) {
        char ch = (char)c;
        switch (state) {
            case S_START:
                if (ch == '"') {
                    state = S_IN_QUOTED;
                } 
                else if (ch == ',') {
                    // empty field
                    return strdup("");
                } 
                else if (ch == '\r') {
                    continue;
                } 
                else if (ch == '\n') {
                    *end_of_record = true;
                    return strdup("");
                } 
                else {
                    // normal char
                    if (append_char(&buf, &len, &cap, ch) < 0) { *error = true; free(buf); return NULL; }
                    state = S_IN_FIELD;
                }
                break;

            case S_IN_FIELD:
                if (ch == ',') {
                    return buf ? buf : strdup("");
                } 
                else if (ch == '\n') {
                    *end_of_record = true;
                    return buf ? buf : strdup("");
                } 
                else if (ch == '\r') {
                    continue;
                } 
                else {
                    if (append_char(&buf, &len, &cap, ch) < 0) { *error = true; free(buf); return NULL; }
                }
                break;

            case S_IN_QUOTED:
                if (ch == '"') {
                    state = S_IN_QUOTED_QUOTE;
                } 
                else {
                    if (append_char(&buf, &len, &cap, ch) < 0) { *error = true; free(buf); return NULL; }
                }
                break;

            case S_IN_QUOTED_QUOTE:
                if (ch == '"') {
                    // escaped quote
                    if (append_char(&buf, &len, &cap, '"') < 0) { *error = true; free(buf); return NULL; }
                    state = S_IN_QUOTED;
                } 
                else if (ch == ',') {
                    return buf ? buf : strdup("");
                } 
                else if (ch == '\n') {
                    *end_of_record = true;
                    return buf ? buf : strdup("");
                } 
                else if (ch == '\r') {
                    // might be CRLF, so peek next char
                    int next = fgetc(fp);
                    if (next == '\n') {
                        *end_of_record = true;
                        return buf ? buf : strdup("");
                    } 
                    else if (next != EOF) {
                        ungetc(next, fp);
                        // treat as end-of-field
                        return buf ? buf : strdup("");
                    } 
                    else {
                        *end_of_record = true;
                        return buf ? buf : strdup("");
                    }
                } 
                else {
                    // A quote followed by other chars.
                    ungetc(ch, fp);
                    return buf ? buf : strdup("");
                }
                break;
        }
    }

    // EOF reached
    if (state == S_START) {
        // no more fields
        free(buf);
        return NULL;
    } 
    else {
        // return whatever it has
        return buf ? buf : strdup("");
    }
}

// read header row and returns array of strings.
// ncols set to number of columns read.
static char **read_header(FILE *fp, size_t *ncols) {
    *ncols = 0;
    size_t cap = 16;
    char **cols = malloc(sizeof(char *) * cap);
    if (!cols) return NULL;

    while (1) {
        bool end_of_record = false, error = false;
        char *f = parse_csv_field(fp, &end_of_record, &error);
        if (error) {
            for (size_t i = 0; i < *ncols; ++i) free(cols[i]);
            free(cols);
            return NULL;
        }
        if (f == NULL) {
            // no header found
            if (*ncols == 0) {
                free(cols);
                return NULL;
            } 
            else {
                break;
            }
        }
        // grow array if needed
        if (*ncols + 1 >= cap) {
            cap *= 2;
            char **tmp = realloc(cols, sizeof(char *) * cap);
            if (!tmp) {
                for (size_t i = 0; i < *ncols; ++i) free(cols[i]);
                free(cols);
                return NULL;
            }
            cols = tmp;
        }
        cols[(*ncols)++] = f;
        if (end_of_record) break;
    }

    cols[*ncols] = NULL;
    return cols;
}

// write a single JSON object given headers and values.
static int write_json_object(FILE *out, char **categories, char **values, size_t ncols) {
    if (fprintf(out, "  {") < 0) return -1;
    for (size_t i = 0; i < ncols; ++i) {
        const char *key = categories[i] ? categories[i] : "";
        const char *val = values[i] ? values[i] : "";

        fputs("\"", out);
        // write key
        for (const char *p = key; *p; ++p) {
            if (*p == '"' || *p == '\\') fputc('\\', out);
            if ((unsigned char)*p < 0x20) {
                // control char
                fprintf(out, "\\u%04x", (unsigned char)*p);
            } 
            else {
                fputc(*p, out);
            }
        }
        fputs("\": ", out);

        // write value as string
        fputc('"', out);

        for (const char *p = val; *p; ++p) {
            if (*p == '"' || *p == '\\') fputc('\\', out);
            else if (*p == '\b') fputs("\\b", out);
            else if (*p == '\f') fputs("\\f", out);
            else if (*p == '\n') fputs("\\n", out);
            else if (*p == '\r') fputs("\\r", out);
            else if (*p == '\t') fputs("\\t", out);
            else if ((unsigned char)*p < 0x20) fprintf(out, "\\u%04x", (unsigned char)*p);
            else fputc(*p, out);
        }
        fputc('"', out);

        if (i + 1 < ncols) fputs(", ", out);
    }
    if (fprintf(out, " }") < 0) return -1;
    return 0;
}

static void free_string_array(char **arr) {
    if (!arr) return;
    for (size_t i = 0; arr[i] != NULL; ++i) free(arr[i]);
    free(arr);
}

int main(int argc, char *argv[]) {
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <input.csv> <output.json>\n", argv[0]);
        return 1;
    }

    const char *file = argv[1];
    const char *output = argv[2];

    // ensure output doesn't already exist
    if (access(output, F_OK) == 0) {
        fprintf(stderr, "Error: output file '%s' already exists\n", output);
        return 1;
    }

    FILE *inf = fopen(file, "r");
    if (!inf) {
        fprintf(stderr, "Failed to open input file '%s': %s\n", file, strerror(errno));
        return 1;
    }

    FILE *outf = fopen(output, "w");
    if (!outf) {
        fprintf(stderr, "Failed to open output file '%s' for writing: %s\n", output, strerror(errno));
        fclose(inf);
        return 1;
    }

    // read header
    size_t ncols = 0;
    char **headers = read_header(inf, &ncols);
    if (!headers) {
        fprintf(stderr, "Empty CSV or failed to read header\n");
        fclose(inf);
        fclose(outf);
        return 1;
    }

    // Start JSON array
    if (fprintf(outf, "[\n") < 0) {
        perror("write");
        free_string_array(headers);
        fclose(inf);
        fclose(outf);
        return 1;
    }

    bool first_record = true;
    while (1) {
        // read one row with up to ncols fields
        char **values = calloc(ncols + 1, sizeof(char *));
        if (!values) {
            perror("malloc");
            break;
        }

        size_t i;
        bool eof_row = false;
        for (i = 0; i < ncols; ++i) {
            bool end_of_record = false, error = false;
            char *f = parse_csv_field(inf, &end_of_record, &error);

            if (error) {
                fprintf(stderr, "Parse error\n");
                // cleanup
                for (size_t j = 0; j < ncols; ++j) free(values[j]);
                free(values);
                free_string_array(headers);
                fclose(inf);
                fclose(outf);
                return 0;
            }

            if (f == NULL) {
                // EOF reached
                eof_row = true;
                // fill remaining fields with empty strings
                values[i] = strdup("");
                for (size_t k = i + 1; k < ncols; ++k) values[k] = strdup("");
                break;
            } else {
                values[i] = f;
            }
            if (end_of_record) {
                // if there are fewer fields than headers
                for (size_t k = i + 1; k < ncols; ++k) values[k] = strdup("");
                break;
            }
        }

        // if EOF and first and all empty then break
        if (eof_row && values[0] && values[0][0] == '\0' && ncols == 0) {
            free(values);
            break;
        }
        // check if actually reached EOF before producing any fields
        if (values[0] == NULL) {
            free(values);
            break;
        }

        // Write JSON
        if (!first_record) {
            if (fprintf(outf, ",\n") < 0) {
                perror("write");
                free_string_array(values);
                break;
            }
        } 
        else {
            first_record = false;
        }

        if (write_json_object(outf, headers, values, ncols) < 0) {
            perror("write");
            free_string_array(values);
            break;
        }

        free_string_array(values);

        // if last parse returned EOF
        if (feof(inf)) break;
    }

    // end JSON array
    if (fprintf(outf, "\n]\n") < 0) perror("write");
}
