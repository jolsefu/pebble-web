# Stage 1: Compile Pebble on Linux
FROM ubuntu:24.04 AS builder

RUN apt-get update && apt-get install -y --no-install-recommends \
    gcc libc6-dev flex bison \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /build
COPY l.l y.y tools.c mips_tools.c menu.c ./

RUN bison -d -y y.y \
    && flex l.l \
    && gcc -O2 y.tab.c lex.yy.c -o pebble

# Stage 2: Minimal runtime with ttyd only
FROM ubuntu:24.04

RUN apt-get update && apt-get install -y --no-install-recommends \
    ttyd \
    && rm -rf /var/lib/apt/lists/* \
    && useradd -m -s /bin/sh pebble

WORKDIR /app
COPY --from=builder /build/pebble /app/pebble
RUN chmod 755 /app/pebble

USER pebble
EXPOSE 7681

CMD ["sh", "-c", "exec ttyd -W -p ${PORT:-7681} -t fontSize=16 /app/pebble"]