/* Smoke test: the SDK headers compile as host code against tests/harness/op1_host.h and the pure helpers work. */
#include "op1_plugin.h"
#include "op1_feature.h"
#include "op1_feature_seq.h"
#include "test_util.h"

int main(void)
{
    CHECK_EQ(op1_sat16(40000), 32767);
    CHECK_EQ(op1_sat16(-40000), -32768);
    CHECK_EQ(op1_sat16(123), 123);
    CHECK_EQ(op1_mul16(16384, 16384), 8192);

    for (int semi = -24; semi <= 24; semi++) {
        int16_t w = op1_semi_word(semi * 100);
        CHECK_EQ(op1_semi_cents(w), semi * 100);
    }

    op1_beat_t b; op1_beat_clock(&b);
    CHECK_EQ(b.len, 0);
    host_beat()->len = 22050 << 14; host_beat()->next = 100;
    op1_beat_clock(&b);
    CHECK_EQ(b.len, 22050 << 14);
    CHECK_EQ(b.next, 100);

    host_voice_vel[2] = 127 << 8;
    CHECK_EQ(op1_voice_index(OP1_VOICE(2)), 2);
    CHECK_EQ(op1_voice_vel_gain(OP1_VOICE(2)), 127 * 258);
    CHECK_EQ(op1_seq_key_note(0, 3, 0, OP1_SEQ_CALLER()), 3 + 0x35);
    return TEST_DONE();
}
