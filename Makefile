# Sakarya Universitesi - 2026-2027 Guz Isletim Sistemleri Projesi
# Ortak Derleme Dosyasi (Kisi 1: Sila + Kisi 2: Hafsa; Kisi 3: Muharrem genisletebilir)

CC      := cc
CFLAGS  := -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 -Isrc
LDFLAGS := -pthread

# Kisi 1 (Sila) cekirdek senkronizasyon ve tampon kaynaklari
CORE_SRCS   := src/common/utils.c src/producer.c src/consumer.c
# Kisi 2 (Hafsa) yapilandirma ayristiricisi, kilitlenme tespiti ve Deney 3
HAFSA_SRCS  := src/config_parser.c src/deadlock_detector.c src/exp3_deadlock.c

COMMON_OBJS := $(CORE_SRCS:.c=.o) $(HAFSA_SRCS:.c=.o)

EXP3_BIN    := exp3_runner
TEST_BIN    := test_hafsa

.PHONY: all test exp3 parse-demo clean

all: $(EXP3_BIN) $(TEST_BIN)

$(EXP3_BIN): $(COMMON_OBJS) src/exp3_runner.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

$(TEST_BIN): $(COMMON_OBJS) tests/test_hafsa.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

test: $(TEST_BIN)
	@mkdir -p logs
	./$(TEST_BIN)

exp3: $(EXP3_BIN)
	@mkdir -p logs
	./$(EXP3_BIN) --exp3 configs/exp3_deadlock.cfg --log logs/exp3_deadlock.log

parse-demo: $(EXP3_BIN)
	@mkdir -p logs
	./$(EXP3_BIN) --parse configs/sample_valid.cfg

clean:
	rm -f $(COMMON_OBJS) src/exp3_runner.o tests/test_hafsa.o $(EXP3_BIN) $(TEST_BIN)
