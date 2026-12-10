
#include <unity.h>

#include <string>

#include "transport/http/BodyArena.h"

using namespace awtrix;

static constexpr std::size_t kPlentyOfRoom = 1u << 20;

void setUp() {}
void tearDown() {}

static void test_boot_init_then_simple_body() {
  BodyArena a;
  a.init(64);
  TEST_ASSERT_TRUE(a.ready());

  a.open(64);
  a.append("{\"x\":1}", 7);
  a.finish();
  TEST_ASSERT_EQUAL(static_cast<int>(BodyArena::State::Done), static_cast<int>(a.state()));
  TEST_ASSERT_EQUAL_STRING("{\"x\":1}", std::string(a.view()).c_str());
}

static void test_chunked_append_reassembles() {
  BodyArena a;
  a.init(64);
  a.open(64);
  a.append("abc", 3);
  a.append("def", 3);
  a.append("g", 1);
  a.finish();
  TEST_ASSERT_EQUAL_STRING("abcdefg", std::string(a.view()).c_str());
}

static void test_reuse_across_requests() {
  BodyArena a;
  a.init(32);

  a.open(32);
  a.append("first", 5);
  a.finish();
  TEST_ASSERT_EQUAL_STRING("first", std::string(a.view()).c_str());

  a.open(32);
  a.append("2", 1);
  a.finish();
  TEST_ASSERT_EQUAL_STRING("2", std::string(a.view()).c_str());
}

static void test_route_cap_overflows_without_truncating() {
  BodyArena a;
  a.init(64);
  a.open(8);
  a.append("123456789", 9);
  a.finish();
  TEST_ASSERT_EQUAL(static_cast<int>(BodyArena::State::Overflow),
                    static_cast<int>(a.state()));
  TEST_ASSERT_EQUAL_UINT32(0u, static_cast<uint32_t>(a.view().size()));
}

static void test_overflow_on_the_boundary_chunk() {
  BodyArena a;
  a.init(64);
  a.open(4);
  a.append("123", 3);
  a.append("45", 2);
  a.finish();
  TEST_ASSERT_EQUAL(static_cast<int>(BodyArena::State::Overflow),
                    static_cast<int>(a.state()));
}

static void test_exactly_at_cap_is_fine() {
  BodyArena a;
  a.init(64);
  a.open(4);
  a.append("1234", 4);
  a.finish();
  TEST_ASSERT_EQUAL_STRING("1234", std::string(a.view()).c_str());
}

static void test_cap_over_capacity_is_clamped() {
  BodyArena a;
  a.init(8);
  a.open(1024);
  a.append("123456789", 9);
  a.finish();
  TEST_ASSERT_EQUAL(static_cast<int>(BodyArena::State::Overflow),
                    static_cast<int>(a.state()));
}

static void test_view_is_empty_unless_done() {
  BodyArena a;
  a.init(32);
  TEST_ASSERT_EQUAL_UINT32(0u, static_cast<uint32_t>(a.view().size()));
  a.open(32);
  a.append("data", 4);
  TEST_ASSERT_EQUAL_UINT32(0u, static_cast<uint32_t>(a.view().size()));
}

static void test_empty_body_is_done_and_empty() {
  BodyArena a;
  a.init(32);
  a.open(32);
  a.finish();
  TEST_ASSERT_EQUAL(static_cast<int>(BodyArena::State::Done), static_cast<int>(a.state()));
  TEST_ASSERT_EQUAL_UINT32(0u, static_cast<uint32_t>(a.view().size()));
}

static void test_release_makes_arena_absent() {
  BodyArena a;
  a.init(64);
  a.open(64);
  a.append("data", 4);
  a.finish();

  a.release();
  TEST_ASSERT_FALSE(a.ready());
  TEST_ASSERT_EQUAL(static_cast<int>(BodyArena::State::Idle), static_cast<int>(a.state()));
  TEST_ASSERT_EQUAL_UINT32(0u, static_cast<uint32_t>(a.view().size()));
}

static void test_release_on_absent_arena_is_a_noop() {
  BodyArena a;
  TEST_ASSERT_FALSE(a.ready());
  a.release();
  a.release();
  TEST_ASSERT_FALSE(a.ready());
}

static void test_transient_lazy_init_release_cycle() {
  BodyArena a;
  a.init(16 * 1024);
  a.open(16 * 1024);
  a.append("bigsource", 9);
  a.finish();
  TEST_ASSERT_EQUAL_STRING("bigsource", std::string(a.view()).c_str());
  a.release();
  TEST_ASSERT_FALSE(a.ready());

  a.init(16 * 1024);
  a.open(16 * 1024);
  a.append("again", 5);
  a.finish();
  TEST_ASSERT_EQUAL_STRING("again", std::string(a.view()).c_str());
  a.release();
}

// The buffer is exactly the declared length, so a 7-byte body costs 7 bytes however much room
// the device had to spare.
static void test_a_body_costs_its_own_length_and_no_more() {
  BodyArena a;
  a.init(7);
  TEST_ASSERT_EQUAL_UINT32(7u, static_cast<uint32_t>(a.capacity()));
  a.open(8192);
  a.append("abcdefg", 7);
  a.finish();
  TEST_ASSERT_EQUAL_STRING("abcdefg", std::string(a.view()).c_str());
}

// A client that understates Content-Length must not write past the buffer it paid for.
static void test_understated_content_length_cannot_overrun() {
  BodyArena a;
  a.init(4);
  a.open(8192);
  a.append("1234", 4);
  a.append("5678", 4);
  a.finish();
  TEST_ASSERT_EQUAL(static_cast<int>(BodyArena::State::Overflow), static_cast<int>(a.state()));
}

// openArena is what HttpApiServer::collectBody calls at RAW_START for every raw body;
// HttpApiServer.cpp itself is Arduino-only and cannot be unit tested, so this is the
// closest host-testable proxy for that seam.
static void test_open_arena_declared_length_fits() {
  BodyArena a;
  openArena(a, 400, 1000, 400);
  TEST_ASSERT_TRUE(a.ready());
  TEST_ASSERT_EQUAL_UINT32(400u, static_cast<uint32_t>(a.capacity()));
  TEST_ASSERT_EQUAL(static_cast<int>(BodyArena::State::Open), static_cast<int>(a.state()));
  const std::string body(400, 'x');
  a.append(body.data(), body.size());
  a.finish();
  TEST_ASSERT_EQUAL_UINT32(400u, static_cast<uint32_t>(a.view().size()));
}

// A declared length past the ceiling could never fit, so it is turned away without a byte being
// allocated for it.
static void test_open_arena_allocates_nothing_for_a_length_past_the_ceiling() {
  BodyArena past;
  openArena(past, 5000, 1000, kPlentyOfRoom);
  TEST_ASSERT_FALSE(past.ready());
  TEST_ASSERT_EQUAL_UINT32(0u, static_cast<uint32_t>(past.capacity()));
  TEST_ASSERT_EQUAL(static_cast<int>(BodyArena::State::Overflow), static_cast<int>(past.state()));
}

// No declared length is an empty body, not a body too large for the device: WebServer reads
// nothing for it either. Leaving it Idle rather than Overflow is what keeps the empty upload
// answered as the empty upload it is, instead of as a refusal quoting a size nobody sent.
static void test_open_arena_leaves_an_undeclared_length_idle() {
  BodyArena undeclared;
  openArena(undeclared, 0, 8192, kPlentyOfRoom);
  TEST_ASSERT_FALSE(undeclared.ready());
  TEST_ASSERT_EQUAL_UINT32(0u, static_cast<uint32_t>(undeclared.capacity()));
  TEST_ASSERT_EQUAL(static_cast<int>(BodyArena::State::Idle),
                    static_cast<int>(undeclared.state()));

  // Even on an arena still carrying a buffer from the request before it.
  BodyArena reused;
  openArena(reused, 500, 8192, kPlentyOfRoom);
  TEST_ASSERT_TRUE(reused.ready());
  openArena(reused, 0, 8192, kPlentyOfRoom);
  TEST_ASSERT_FALSE(reused.ready());
  TEST_ASSERT_EQUAL(static_cast<int>(BodyArena::State::Idle), static_cast<int>(reused.state()));
}

// "Declared past the ceiling" and "got a buffer and overran it" both have to end in Overflow,
// because that single state is what takeBody() answers the request on. The client is told the
// same thing either way: the difference is not one it can act on.
static void test_both_ways_of_not_fitting_end_in_overflow() {
  BodyArena refused;
  openArena(refused, 5000, 1000, kPlentyOfRoom);
  TEST_ASSERT_FALSE(refused.ready());
  TEST_ASSERT_EQUAL(static_cast<int>(BodyArena::State::Overflow),
                    static_cast<int>(refused.state()));

  BodyArena overran;
  openArena(overran, 100, 1000, kPlentyOfRoom);
  const std::string body(101, 'x');
  overran.append(body.data(), body.size());
  overran.finish();
  TEST_ASSERT_TRUE(overran.ready());
  TEST_ASSERT_EQUAL(static_cast<int>(BodyArena::State::Overflow),
                    static_cast<int>(overran.state()));
}

// The oversized-declared-length refusal must hold even when the arena still carries a buffer
// from an earlier request on the same connection, not just on a freshly constructed one.
static void test_open_arena_refuses_even_on_a_reused_arena() {
  BodyArena a;
  openArena(a, 500, 1000, kPlentyOfRoom);
  TEST_ASSERT_TRUE(a.ready());

  openArena(a, 5000, 1000, kPlentyOfRoom);
  TEST_ASSERT_FALSE(a.ready());
  TEST_ASSERT_EQUAL_UINT32(0u, static_cast<uint32_t>(a.capacity()));
  TEST_ASSERT_EQUAL(static_cast<int>(BodyArena::State::Overflow), static_cast<int>(a.state()));
}

// takeBody() reads "did the arena take charge of this body" off the arena's own state, and that
// is what picks the ceiling its refusal quotes. Every state a body the arena collected can leave
// behind has to choose the stored reading; only one it never held may be measured fresh.
// A stale stored reading winning over a fresh one is the bug this pins: a small upload would be
// refused against a ceiling belonging to some earlier request.
static void test_the_arena_state_decides_which_ceiling_is_quoted() {
  const std::size_t stored = 5000, live = 3000;

  BodyArena refused;
  openArena(refused, 9000, stored, kPlentyOfRoom);
  TEST_ASSERT_EQUAL_UINT32(
      static_cast<uint32_t>(stored),
      static_cast<uint32_t>(sourceCeilingFor(refused.state() != BodyArena::State::Idle, stored,
                                             live)));

  BodyArena overran;
  openArena(overran, 100, stored, kPlentyOfRoom);
  const std::string body(101, 'x');
  overran.append(body.data(), body.size());
  overran.finish();
  TEST_ASSERT_EQUAL_UINT32(
      static_cast<uint32_t>(stored),
      static_cast<uint32_t>(sourceCeilingFor(overran.state() != BodyArena::State::Idle, stored,
                                             live)));

  BodyArena untouched;
  TEST_ASSERT_EQUAL_UINT32(
      static_cast<uint32_t>(live),
      static_cast<uint32_t>(sourceCeilingFor(untouched.state() != BodyArena::State::Idle, stored,
                                             live)));
}

// A source rejection must expose the caller's actual byte ceiling.
static void test_a_refused_source_upload_names_the_room_there_was() {
  for (std::size_t bytes : {0u, 1234u})
    TEST_ASSERT_NOT_EQUAL(std::string::npos, sourceTooLargeMessage(bytes).find(std::to_string(bytes)));
}

// Only a length within the ceiling that got no buffer is a failed allocation.
static void test_only_a_missing_buffer_counts_as_a_failed_allocation() {
  const std::size_t ceiling = 8192;

  BodyArena noMemory;
  openArena(noMemory, 3000, ceiling, 2999);

  BodyArena tooLarge;
  openArena(tooLarge, ceiling + 1, ceiling, kPlentyOfRoom);

  BodyArena overran;
  openArena(overran, 10, ceiling, kPlentyOfRoom);
  overran.append("12345678901", 11);

  BodyArena received;
  openArena(received, 10, ceiling, kPlentyOfRoom);
  received.append("1234567890", 10);
  received.finish();

  BodyArena idle;

  struct Case {
    const char* name;
    const BodyArena& arena;
    int declaredContentLength;
    bool allocationFailed;
  };
  const Case cases[] = {
      {"no memory", noMemory, 3000, true},
      {"no memory, exactly the ceiling", noMemory, static_cast<int>(ceiling), true},
      {"no memory, no length", noMemory, 0, false},
      {"no memory, negative length", noMemory, -1, false},
      {"too large", tooLarge, static_cast<int>(ceiling) + 1, false},
      {"overran", overran, 10, false},
      {"received", received, 10, false},
      {"idle", idle, 3000, false},
  };
  for (const Case& c : cases)
    TEST_ASSERT_EQUAL_MESSAGE(c.allocationFailed,
                              arenaAllocationFailed(c.arena, c.declaredContentLength, ceiling),
                              c.name);
}

// The route gets the arena's own buffer, so a body is in memory once.
static void test_take_hands_over_the_body_without_copying() {
  BodyArena a;
  openArena(a, 400, 8192, kPlentyOfRoom);
  const std::string body(400, 'x');
  a.append(body.data(), body.size());
  a.finish();
  const char* const buffer = a.view().data();

  const std::string taken = a.take();
  TEST_ASSERT_EQUAL_PTR(buffer, taken.data());
  TEST_ASSERT_EQUAL_STRING(body.c_str(), taken.c_str());
  TEST_ASSERT_FALSE(a.ready());
  TEST_ASSERT_EQUAL(static_cast<int>(BodyArena::State::Idle), static_cast<int>(a.state()));

  BodyArena unfinished;
  openArena(unfinished, 400, 8192, kPlentyOfRoom);
  unfinished.append("data", 4);
  TEST_ASSERT_EQUAL_STRING("", unfinished.take().c_str());
  TEST_ASSERT_FALSE(unfinished.ready());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_boot_init_then_simple_body);
  RUN_TEST(test_chunked_append_reassembles);
  RUN_TEST(test_reuse_across_requests);
  RUN_TEST(test_route_cap_overflows_without_truncating);
  RUN_TEST(test_overflow_on_the_boundary_chunk);
  RUN_TEST(test_exactly_at_cap_is_fine);
  RUN_TEST(test_cap_over_capacity_is_clamped);
  RUN_TEST(test_view_is_empty_unless_done);
  RUN_TEST(test_empty_body_is_done_and_empty);
  RUN_TEST(test_release_makes_arena_absent);
  RUN_TEST(test_release_on_absent_arena_is_a_noop);
  RUN_TEST(test_transient_lazy_init_release_cycle);
  RUN_TEST(test_a_body_costs_its_own_length_and_no_more);
  RUN_TEST(test_understated_content_length_cannot_overrun);
  RUN_TEST(test_open_arena_declared_length_fits);
  RUN_TEST(test_open_arena_allocates_nothing_for_a_length_past_the_ceiling);
  RUN_TEST(test_open_arena_leaves_an_undeclared_length_idle);
  RUN_TEST(test_both_ways_of_not_fitting_end_in_overflow);
  RUN_TEST(test_open_arena_refuses_even_on_a_reused_arena);
  RUN_TEST(test_the_arena_state_decides_which_ceiling_is_quoted);
  RUN_TEST(test_a_refused_source_upload_names_the_room_there_was);
  RUN_TEST(test_only_a_missing_buffer_counts_as_a_failed_allocation);
  RUN_TEST(test_take_hands_over_the_body_without_copying);
  return UNITY_END();
}
