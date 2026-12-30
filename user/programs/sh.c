#include <scene.h>
#include <string.h>

#define LINE_MAX 4096U
#define STAGES 8U

struct command {
    const char *args[SCENE_ARG_MAX];
    size_t argc;
    char executable[SCENE_NAME_MAX];
    const char *input;
    const char *output;
    unsigned append;
};

static void error(const char *text) {
    (void)write_all(2, "sh: ", 4);
    (void)write_all(2, text, strlen(text));
    (void)write_all(2, "\n", 1);
}

static int separator(char c) {
    return c == ' ' || c == '\t' || c == '|' || c == '<' || c == '>';
}

/* Decode words into a separate buffer. Operators outside quotes delimit
 * words even when the user omits surrounding whitespace. */
static int parse(const char *line, struct command *commands, char *words) {
    unsigned stage = 0;
    struct command *command = &commands[0];
    char redirect = 0;
    while (*line != 0) {
        if (*line == ' ' || *line == '\t') {
            ++line;
            continue;
        }
        if (*line == '|') {
            if (redirect != 0 || command->argc == 0 || command->output != 0 ||
                ++stage == STAGES) {
                return -1;
            }
            command = &commands[stage];
            ++line;
            continue;
        }
        if (*line == '<' || *line == '>') {
            if (redirect != 0 || (*line == '<' && (stage != 0 || command->input != 0)) ||
                (*line == '>' && command->output != 0)) {
                return -1;
            }
            redirect = *line++;
            if (redirect == '>' && *line == '>') {
                command->append = 1;
                ++line;
            }
            continue;
        }
        const char *word = words;
        char quote = 0;
        while (*line != 0 && (quote != 0 || !separator(*line))) {
            char c = *line++;
            if (quote != 0 && c == quote) {
                quote = 0;
            } else if (quote == 0 && (c == '\'' || c == '"')) {
                quote = c;
            } else {
                if (c == '\\' && quote != '\'') {
                    if (*line == 0) {
                        return -1;
                    }
                    c = *line++;
                }
                *words++ = c;
            }
        }
        if (quote != 0 || (size_t)(words - word) >= SCENE_ARG_LENGTH) {
            return -1;
        }
        *words++ = 0;
        if (redirect == '<') {
            command->input = word;
        } else if (redirect == '>') {
            command->output = word;
        } else if (command->argc == SCENE_ARG_MAX) {
            return -1;
        } else {
            command->args[command->argc++] = word;
        }
        redirect = 0;
    }
    if (redirect != 0 || (command->argc == 0 && (stage != 0 ||
        command->input != 0 || command->output != 0))) {
        return -1;
    }
    return command->argc == 0 ? 0 : (int)stage + 1;
}

static int resolve_command(struct command *command) {
    const char *name = command->args[0];
    if (name[0] == 0) {
        return -1;
    }
    for (size_t j = 0; name[j] != 0; ++j) {
        if (name[j] == '/') {
            return 0;
        }
    }
    const size_t size = strlen(name) + 1U;
    if (size + 5U > sizeof(command->executable)) {
        return -1;
    }
    memcpy(command->executable, "/bin/", 5);
    memcpy(command->executable + 5, name, size);
    command->args[0] = command->executable;
    return 0;
}

static int pipeline(struct command *commands, int count) {
    uint64_t children[STAGES];
    int launched = 0;
    int input = 0;
    int result = 0;
    for (int i = 0; i < count; ++i) {
        struct command *command = &commands[i];
        int channel[2] = {-1, -1};
        int output = 1;
        if (command->input != 0) {
            input = open(command->input, SCENE_O_RDONLY);
        }
        if (input < 0) {
            error("cannot open input");
            result = 1;
            break;
        }
        if (i + 1 < count) {
            if (pipe(channel) < 0) {
                error("cannot create pipe");
                result = 1;
                break;
            }
            output = channel[1];
        } else if (command->output != 0) {
            output = open(command->output, SCENE_O_CREAT | SCENE_O_WRONLY |
                (command->append ? SCENE_O_APPEND : SCENE_O_TRUNC));
        }
        if (output < 0) {
            error("cannot open output");
            result = 1;
            break;
        }
        const int64_t pid = spawn_io(command->argc, command->args, input, output);
        if (input > 2) {
            close(input);
        }
        if (output > 2) {
            close(output);
        }
        input = channel[0];
        if (pid < 0) {
            error("cannot run command");
            result = 127;
            break;
        }
        children[launched++] = (uint64_t)pid;
    }
    if (input > 2) {
        close(input);
    }
    for (int i = 0; i < launched; ++i) {
        struct scene_exit_status status;
        if (waitpid(children[i], &status) < 0 || status.fault != 0) {
            error("program fault");
            result = 1;
        } else if (i == count - 1 && result == 0) {
            result = status.code;
        }
    }
    return result;
}

static int execute(const char *line, int *stop) {
    struct command commands[STAGES];
    char words[LINE_MAX + 1U];
    memset(commands, 0, sizeof(commands));
    const int count = parse(line, commands, words);
    if (count < 0) {
        error("syntax error");
        return 2;
    }
    if (count == 0) {
        return 0;
    }
    struct command *first = commands;
    if (count == 1 && first->input == 0 && first->output == 0) {
        const char *name = first->args[0];
        if (strcmp(name, "exit") == 0) {
            *stop = 1;
            return 0;
        }
        if (strcmp(name, "cd") == 0) {
            if (first->argc > 2 || chdir(first->argc == 2 ? first->args[1] : "/") != 0) {
                error("cannot change directory");
                return 1;
            }
            return 0;
        }
        if (strcmp(name, "help") == 0) {
            puts("Commands  echo cat ls pwd upper wc sleep calc lspci cpu play net ai pkg abi cc mkinit");
            puts("Files  mkdir rm rmdir cp mv    Try mkdir /data/docs");
            puts("Built-ins  cd help exit    Try sleep 0.5");
            puts("Offline assistant  ai ask calculator    F10 shows automation history");
            puts("Try: echo hello | upper    or    ls /bin");
            puts("Save: echo notes > /data/a.txt    Read: cat /data/a.txt");
            return 0;
        }
    }
    for (int i = 0; i < count; ++i) {
        if (resolve_command(&commands[i]) != 0) {
            error("invalid command name");
            return 2;
        }
    }
    return pipeline(commands, count);
}

int main(int argc, char **argv) {
    int stop = 0;
    if (argc == 3 && strcmp(argv[1], "-c") == 0) {
        return execute(argv[2], &stop);
    }
    int batch = argc == 2 && strcmp(argv[1], "-e") == 0;
    if (argc != 1 && !batch) {
        error("usage: sh [-c command | -e]");
        return 2;
    }
    char line[LINE_MAX];
    int status = 0;
    while (!stop) {
        char cwd[SCENE_PATH_CAP];
        if (!batch && (getcwd(cwd, sizeof(cwd)) < 0 || write_all(1, cwd, strlen(cwd)) ||
            write_all(1, " $ ", 3))) {
            return 1;
        }
        size_t length = 0;
        int overflow = 0;
        for (;;) {
            char c;
            const int64_t n = read(0, &c, 1);
            if (n == -SCENE_EIO) {
                error("input line discarded");
                if (batch) return 1;
                length = 0;
                break;
            }
            if (batch && n == 0 && (length || overflow)) break;
            if (n <= 0) {
                return n == 0 ? status : 1;
            }
            if (batch && !c) {
                error("zero byte in script");
                return 2;
            }
            if (c == '\n') {
                break;
            }
            if (length + 1U < sizeof(line)) {
                line[length++] = c;
            } else {
                overflow = 1;
            }
        }
        if (overflow) {
            error("line too long");
            if (batch) return 2;
            continue;
        }
        line[length] = 0;
        status = execute(line, &stop);
        if (batch && status) return status;
    }
    return status;
}
