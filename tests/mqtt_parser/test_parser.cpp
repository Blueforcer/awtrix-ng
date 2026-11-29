#include <PubSubClient.h>
#include <algorithm>
#include <climits>
#include <cstdio>
#include <deque>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

// millis() for the library, from tests/mqtt_parser/clock/Arduino.h: the tests move it.
unsigned long testMillis = 0;

namespace {
unsigned cases = 0, callbacks = 0;
std::string receivedTopic;
std::vector<uint8_t> receivedPayload;
std::string droppedTopic;
uint32_t droppedSize = 0;
std::vector<std::string> received;

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

void advance(unsigned long ms) { testMillis += ms; }

void message(char* topic, uint8_t* payload, unsigned int length) {
  ++callbacks;
  receivedTopic = topic;
  receivedPayload.assign(payload, payload + length);
}

class Socket final : public Client {
 public:
  std::deque<uint8_t> input{0x20, 0x02, 0x00, 0x00};
  std::vector<uint8_t> output;
  bool active = false;
  int connect(IPAddress, uint16_t) override { active = true; return 1; }
  int connect(const char*, uint16_t) override { active = true; return 1; }
  size_t write(uint8_t value) override { output.push_back(value); return 1; }
  size_t write(const uint8_t* values, size_t size) override {
    output.insert(output.end(), values, values + size); return size;
  }
  unsigned reads = 0;
  // Reads fail as on a reset connection, which then reads as closed.
  bool broken = false;
  // At most this many bytes per read, however many are available.
  size_t maxRead = SIZE_MAX;
  int available() override { return static_cast<int>(input.size()); }
  int read() override {
    uint8_t value;
    return read(&value, 1) == 1 ? value : -1;
  }
  int read(uint8_t* buffer, size_t size) override {
    ++reads;
    if (broken) { active = false; return -1; }
    const size_t count = std::min({size, input.size(), maxRead});
    std::copy_n(input.begin(), count, buffer);
    input.erase(input.begin(), input.begin() + static_cast<std::ptrdiff_t>(count));
    return static_cast<int>(count);
  }
  int peek() override { return input.empty() ? -1 : input.front(); }
  void flush() override {}
  void stop() override { active = false; }
  uint8_t connected() override { return active; }
  operator bool() override { return active; }
};

class Sink final : public Stream {
 public:
  std::vector<uint8_t> received;
  size_t write(uint8_t value) override { received.push_back(value); return 1; }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
};

struct Fixture {
  Socket socket;
  PubSubClient client{socket};
  // A timeout of 0 rejects a packet that is not complete in what has arrived.
  explicit Fixture(uint16_t timeout = 0) {
    callbacks = 0; receivedTopic.clear(); receivedPayload.clear();
    client.setServer(IPAddress(127, 0, 0, 1), 1883);
    client.setBufferSize(8192);
    client.setSocketTimeout(timeout);
    client.setCallback(message);
    require(client.connect("fixture"), "fixture MQTT connection");
    socket.output.clear();
  }
  void receive(const std::vector<uint8_t>& packet) { socket.input.insert(socket.input.end(), packet.begin(), packet.end()); }
};

std::vector<uint8_t> publish(const std::string& topic, const std::vector<uint8_t>& payload, bool qos1 = false,
                             uint16_t id = 7) {
  std::vector<uint8_t> packet{static_cast<uint8_t>(qos1 ? 0x32 : 0x30)};
  size_t remaining = 2 + topic.size() + (qos1 ? 2 : 0) + payload.size();
  do {
    uint8_t digit = remaining % 128;
    remaining /= 128;
    packet.push_back(digit | (remaining ? 128 : 0));
  } while (remaining);
  packet.push_back(static_cast<uint8_t>(topic.size() >> 8));
  packet.push_back(static_cast<uint8_t>(topic.size()));
  packet.insert(packet.end(), topic.begin(), topic.end());
  if (qos1) { packet.push_back(static_cast<uint8_t>(id >> 8)); packet.push_back(static_cast<uint8_t>(id)); }
  packet.insert(packet.end(), payload.begin(), payload.end());
  return packet;
}

void dropped(const char* topic, uint32_t size) {
  droppedTopic = topic;
  droppedSize = size;
}

void oversizedPackets() {
  for (const bool qos1 : {false, true}) {
    Fixture fixture;
    droppedTopic.clear(); droppedSize = 0;
    fixture.client.setDroppedCallback(dropped);
    const auto big = publish("evcc/state", std::vector<uint8_t>(9800, 0x41), qos1);
    fixture.receive(big);
    fixture.receive(publish("next", {'o', 'k'}));
    require(fixture.client.loop() && fixture.socket.active, "oversized packet disconnected");
    require(droppedTopic == "evcc/state" && droppedSize == big.size(), "oversized packet not dropped");
    if (qos1) require(fixture.socket.output == std::vector<uint8_t>({0x40, 2, 0, 7}), "dropped QoS1 not acknowledged");
    else require(fixture.socket.output.empty(), "dropped QoS0 acknowledged");
    require(fixture.client.loop() && fixture.client.connected(), "link lost after oversized packet");
    require(callbacks == 1 && receivedTopic == "next" && receivedPayload == std::vector<uint8_t>({'o', 'k'}),
            "packet after oversized one lost, or the oversized one reached the callback");
    ++cases;
  }
}

void validPackets() {
  for (const bool qos1 : {false, true}) {
    for (const std::vector<uint8_t>& payload : {std::vector<uint8_t>{}, std::vector<uint8_t>{'o', 'k'},
                                             std::vector<uint8_t>(8175, 0x55)}) {
      Fixture fixture;
      fixture.receive(publish("contract/x", payload, qos1));
      require(fixture.client.loop(), "valid packet disconnected");
      require(callbacks == 1 && receivedTopic == "contract/x" && receivedPayload == payload, "valid packet callback changed");
      if (qos1) require(fixture.socket.output == std::vector<uint8_t>({0x40, 2, 0, 7}), "QoS1 acknowledgement changed");
      else require(fixture.socket.output.empty(), "QoS0 unexpectedly acknowledged");
      ++cases;
    }
  }
}

void invalidPackets() {
  const std::vector<std::vector<uint8_t>> malformed{
      {0x30, 0x02, 0xff, 0xff}, // Topic length exceeds the packet.
      {0x30, 0x00}, {0x30, 0x01, 0x00}, {0x30, 0x02, 0x00, 0x00},
      {0x30, 0x04, 0x00, 0x05, 'a', 'b'},
      {0x32, 0x03, 0x00, 0x01, 'a'}, // missing QoS1 packet ID
      {0x32, 0x04, 0x00, 0x01, 'a', 0}, // truncated packet ID
      {0x34, 0x05, 0x00, 0x01, 'a', 0, 7}, // unsupported QoS2
      {0x36, 0x05, 0x00, 0x01, 'a', 0, 7}, // reserved QoS
      {0x30, 0x80, 0x80, 0x80, 0x80, 0x00}, // malformed remaining length
      {0x30, 0x03, 0x00}, {0x30, 0x05, 0x00, 0x01, 'a'}, // truncated body
      {0x30, 0xff, 0xff, 0xff, 0x7f} // huge body times out
  };
  for (const auto& packet : malformed) {
    for (const bool callback : {true, false}) {
      Fixture fixture;
      if (!callback) fixture.client.setCallback(nullptr);
      fixture.receive(packet);
      require(!fixture.client.loop(), "malformed packet accepted");
      require(!fixture.socket.active && callbacks == 0, "malformed packet reached callback or stayed connected");
      ++cases;
    }
  }
  Fixture tiny;
  tiny.client.setBufferSize(4);
  tiny.receive({0x30, 0x03, 0x00, 0x01, 'a'});
  require(!tiny.client.loop() && callbacks == 0, "tiny buffer overflow");
  ++cases;
}

void streamedPackets() {
  Fixture fixture;
  Sink sink;
  fixture.client.setBufferSize(32);
  fixture.client.setStream(sink);
  const std::vector<uint8_t> payload(4096, 0x5a);
  fixture.receive(publish("topic", payload));
  require(fixture.client.loop() && sink.received == payload, "valid streamed payload changed");
  ++cases;
  Fixture tooLong;
  tooLong.client.setBufferSize(32);
  tooLong.client.setStream(sink);
  tooLong.receive(publish(std::string(64, 'x'), {}));
  require(!tooLong.client.loop() && callbacks == 0, "streamed topic overflow");
  ++cases;
}

// connect() spins until CONNACK or the timeout, which never comes on the test clock, so a reconnect
// polls a bounded number of times instead.
bool reconnect(Fixture& fixture) {
  fixture.socket.input = {0x20, 0x02, 0x00, 0x00};
  if (!fixture.client.beginConnect("again", nullptr, nullptr, nullptr, 0, false, nullptr, true)) return false;
  for (int i = 0; i < 4; ++i) {
    const int answer = fixture.client.pollConnect(false);
    if (answer != 0) return answer > 0;
  }
  return false;
}

// Bytes arrive in pieces across loop() calls; the packet is dispatched once, when it is complete.
bool deliver(Fixture& fixture, const std::vector<uint8_t>& bytes, size_t chunk) {
  for (size_t at = 0; at < bytes.size(); at += chunk) {
    const auto end = bytes.begin() + static_cast<std::ptrdiff_t>(std::min(bytes.size(), at + chunk));
    fixture.socket.input.insert(fixture.socket.input.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at), end);
    if (!fixture.client.loop()) return false;
  }
  return true;
}

void splitPackets() {
  for (const bool qos1 : {false, true}) {
    for (const size_t size : {size_t{2}, size_t{3400}}) {
      Fixture fixture{5};
      const std::vector<uint8_t> payload(size, 0x61);
      const auto packet = publish("pixbar/frame", payload, qos1);
      require(deliver(fixture, std::vector<uint8_t>(packet.begin(), packet.end() - 1), 1), "partial packet closed the link");
      require(callbacks == 0 && fixture.socket.output.empty(), "partial packet dispatched");
      require(deliver(fixture, {packet.back()}, 1) && callbacks == 1, "completed packet not dispatched");
      require(receivedTopic == "pixbar/frame" && receivedPayload == payload, "split packet changed");
      if (qos1) require(fixture.socket.output == std::vector<uint8_t>({0x40, 2, 0, 7}), "split QoS1 not acknowledged");
      ++cases;
    }
  }
}

// Every split point: inside the fixed header, between the remaining-length bytes, in the topic
// length, the topic, the packet ID and the payload.
void everySplitPoint() {
  for (const bool qos1 : {false, true}) {
    const std::vector<uint8_t> payload(200, 0x42);
    const auto packet = publish("a/b", payload, qos1);
    require(packet[1] & 0x80, "fixture needs a two-byte remaining length");
    for (size_t split = 1; split < packet.size(); ++split) {
      Fixture fixture{5};
      fixture.socket.input.assign(packet.begin(), packet.begin() + static_cast<std::ptrdiff_t>(split));
      require(fixture.client.loop() && callbacks == 0, "first part dispatched or rejected");
      fixture.socket.input.insert(fixture.socket.input.end(), packet.begin() + static_cast<std::ptrdiff_t>(split), packet.end());
      require(fixture.client.loop() && callbacks == 1, "second part not dispatched");
      require(receivedTopic == "a/b" && receivedPayload == payload, "split point changed the packet");
    }
    ++cases;
  }
}

// What has arrived is read in one call per chunk, not one per byte.
void chunkedReads() {
  Fixture fixture;
  const std::vector<uint8_t> payload(8175, 0x55);
  fixture.receive(publish("contract/x", payload));
  fixture.socket.reads = 0;
  require(fixture.client.loop() && callbacks == 1 && receivedPayload == payload, "large packet changed");
  require(fixture.socket.reads <= 4, "packet read a byte at a time");
  ++cases;
}

// One loop() call works off a backlog in order, and the reader never takes bytes of the next packet
// before the one in hand is dispatched.
const Socket* batchSocket = nullptr;
std::vector<size_t> leftAtCallback;

void severalPackets() {
  Fixture fixture;
  const auto first = publish("one", {'1'});
  const auto second = publish("two", {'2', '2'}, true);
  const std::vector<uint8_t> pong{0xd0, 0x00};
  const auto third = publish("three", std::vector<uint8_t>(300, '3'));
  for (const auto* packet : {&first, &second, &pong, &third}) fixture.receive(*packet);
  fixture.client.setCallback([](char* topic, uint8_t* payload, unsigned int length) {
    message(topic, payload, length);
    received.push_back(topic);
    leftAtCallback.push_back(batchSocket->input.size());
  });
  batchSocket = &fixture.socket;
  received.clear(); leftAtCallback.clear();
  require(fixture.client.loop(), "batch closed the link");
  require(received == std::vector<std::string>({"one", "two", "three"}) && fixture.socket.input.empty(),
          "batch not worked off in one call, in order");
  require(leftAtCallback == std::vector<size_t>({second.size() + pong.size() + third.size(), pong.size() + third.size(), 0}),
          "read past the packet being dispatched");
  require(receivedPayload == std::vector<uint8_t>(300, '3'), "last payload changed");
  require(fixture.socket.output == std::vector<uint8_t>({0x40, 2, 0, 7}), "QoS1 in a batch not acknowledged");
  ++cases;
}

// A slow handler leaves the rest of a backlog for the next calls instead of holding up the loop.
void backlogBudget() {
  // Also with millis() wrapping around in the middle of the batch.
  for (const unsigned long start : {0UL, ULONG_MAX - 2}) {
    Fixture fixture;
    testMillis = start;
    for (int i = 0; i < 6; ++i) fixture.receive(publish("slow", {'x'}));
    fixture.client.setCallback([](char* topic, uint8_t* payload, unsigned int length) {
      message(topic, payload, length);
      advance(4);
    });
    require(fixture.client.loop() && callbacks == 2, "backlog budget ignored");
    for (int i = 0; i < 6 && callbacks < 6; ++i) require(fixture.client.loop(), "backlog closed the link");
    require(callbacks == 6 && fixture.socket.input.empty(), "backlog lost");
    testMillis = 0;
    ++cases;
  }
}

// A handler that disconnects ends the batch; the packets behind it are left unread.
PubSubClient* quitter = nullptr;

void disconnectInBatch() {
  Fixture fixture;
  const auto second = publish("two", {'2'});
  fixture.receive(publish("one", {'1'}));
  fixture.receive(second);
  quitter = &fixture.client;
  fixture.client.setCallback([](char* topic, uint8_t* payload, unsigned int length) {
    message(topic, payload, length);
    quitter->disconnect();
  });
  require(fixture.client.loop() && callbacks == 1 && receivedTopic == "one", "batch went on after a disconnect");
  require(!fixture.socket.active && fixture.client.state() == MQTT_DISCONNECTED &&
          fixture.socket.output == std::vector<uint8_t>({0xe0, 0x00}) && fixture.socket.input.size() == second.size(),
          "disconnect from the handler changed");
  require(!fixture.client.loop() && callbacks == 1, "disconnected client handled a packet");
  ++cases;
}

// Outgoing packets between loop() calls must not overwrite the part of a packet read so far.
void sendingDuringPartialPacket() {
  Fixture fixture{5};
  const std::vector<uint8_t> payload(1000, 0x37);
  const auto packet = publish("in/topic", payload, true);
  fixture.socket.input.assign(packet.begin(), packet.begin() + 600);
  require(fixture.client.loop() && callbacks == 0, "partial packet dispatched");
  require(fixture.client.publish("out/state", "online", true), "publish during a partial packet");
  require(fixture.client.subscribe("out/cmd/#") && fixture.client.unsubscribe("out/old"), "subscribe during a partial packet");
  require(fixture.client.beginPublish("out/doc", 3, false) && fixture.client.write(reinterpret_cast<const uint8_t*>("abc"), 3) == 3,
          "streamed publish during a partial packet");
  fixture.socket.output.clear();
  fixture.socket.input.insert(fixture.socket.input.end(), packet.begin() + 600, packet.end());
  require(fixture.client.loop() && callbacks == 1, "packet lost after sending");
  require(receivedTopic == "in/topic" && receivedPayload == payload, "sending corrupted the partial packet");
  require(fixture.socket.output == std::vector<uint8_t>({0x40, 2, 0, 7}), "packet ID corrupted by sending");
  ++cases;
}

// A packet that stops arriving is rejected after the socket timeout without a new byte of it, with
// its own state. The test clock stands still in loop(), so a loop() that waited would never return.
void stalledPackets() {
  Fixture fixture{1};
  const auto packet = publish("slow/topic", std::vector<uint8_t>(100, 0x11));
  fixture.socket.input.assign(packet.begin(), packet.begin() + 40);
  require(fixture.client.loop(), "partial packet rejected");
  for (int i = 0; i < 9; ++i) {
    advance(111);
    require(fixture.client.loop(), "packet rejected before the timeout");
  }
  advance(1);
  require(!fixture.client.loop() && !fixture.socket.active && fixture.client.state() == MQTT_READ_TIMEOUT &&
          callbacks == 0, "stalled packet kept the link");
  ++cases;

  // A trickle that keeps arriving is not a stall, however long the packet takes in all.
  Fixture trickle{1};
  trickle.socket.input.assign(packet.begin(), packet.begin() + 40);
  for (size_t at = 40; at < packet.size(); at += 20) {
    require(trickle.client.loop(), "slow packet rejected while bytes arrive");
    advance(900);
    require(trickle.client.loop(), "slow packet rejected while bytes arrive");
    const auto end = packet.begin() + static_cast<std::ptrdiff_t>(std::min(packet.size(), at + 20));
    trickle.socket.input.insert(trickle.socket.input.end(), packet.begin() + static_cast<std::ptrdiff_t>(at), end);
  }
  require(trickle.client.loop() && callbacks == 1 && receivedTopic == "slow/topic", "slow packet lost");
  ++cases;

  for (const std::vector<uint8_t>& head : {std::vector<uint8_t>{0x30}, std::vector<uint8_t>{0x30, 0x80}}) {
    Fixture header{1};
    header.receive(head);
    require(header.client.loop(), "partial fixed header rejected early");
    advance(1000);
    require(!header.client.loop() && header.client.state() == MQTT_READ_TIMEOUT, "stalled fixed header kept the link");
    ++cases;
  }
}

// The keepalive ping goes out while a packet is half read, and the PINGRESP after it is still seen.
void pingDuringPartialPacket() {
  Fixture fixture{5};
  fixture.client.setKeepAlive(1);
  const std::vector<uint8_t> payload(500, 0x21);
  const auto packet = publish("in/frame", payload);
  fixture.socket.input.assign(packet.begin(), packet.begin() + 100);
  require(fixture.client.loop() && callbacks == 0, "partial packet dispatched");
  advance(1001);
  require(fixture.client.loop() && fixture.socket.output == std::vector<uint8_t>({0xc0, 0x00}), "no PINGREQ while partial");
  fixture.socket.output.clear();
  fixture.socket.input.insert(fixture.socket.input.end(), packet.begin() + 100, packet.end());
  fixture.receive({0xd0, 0x00});
  require(fixture.client.loop(), "PINGRESP closed the link");
  require(callbacks == 1 && receivedPayload == payload && fixture.socket.input.empty(), "packet before PINGRESP changed");
  // An unanswered ping would now time the link out; an answered one sends the next ping.
  advance(1001);
  require(fixture.client.loop() && fixture.socket.output == std::vector<uint8_t>({0xc0, 0x00}), "PINGRESP not seen");
  ++cases;
}

// Bytes of a packet that never completes are not traffic: the keepalive still times the link out.
void trickleBoundedByKeepalive() {
  Fixture fixture{5};
  fixture.client.setKeepAlive(1);
  const auto packet = publish("never/done", std::vector<uint8_t>(100, 0x22));
  bool open = true;
  for (size_t at = 0; open && at < packet.size() - 1; ++at) {
    fixture.receive({packet[at]});
    open = fixture.client.loop();
    advance(400);
  }
  require(!open && fixture.client.state() == MQTT_CONNECTION_TIMEOUT && callbacks == 0, "trickle outlived the keepalive");
  ++cases;
}

// Resizing the buffer under a half-read packet closes the link: the bytes so far were checked
// against the old size and the rest of the stream cannot be found again.
void resizeDuringPartialPacket() {
  for (const uint16_t size : {uint16_t{64}, uint16_t{16384}}) {
    Fixture fixture{5};
    const auto packet = publish("in/big", std::vector<uint8_t>(3000, 0x44));
    fixture.socket.input.assign(packet.begin(), packet.begin() + 1500);
    require(fixture.client.loop() && callbacks == 0, "partial packet dispatched");
    require(fixture.client.setBufferSize(size), "resize refused");
    fixture.socket.input.insert(fixture.socket.input.end(), packet.begin() + 1500, packet.end());
    require(!fixture.client.loop() && !fixture.socket.active && fixture.client.state() == MQTT_DISCONNECTED &&
            callbacks == 0, "resize kept a half-read packet");
    require(reconnect(fixture) && deliver(fixture, publish("in/small", {'s'}), 2) &&
            callbacks == 1 && receivedTopic == "in/small", "link not usable after a resize");
    ++cases;
  }
}

// A reset connection mid-packet loses that packet only; the next connection starts clean.
void brokenSocketMidPacket() {
  Fixture fixture{5};
  const auto packet = publish("in/lost", std::vector<uint8_t>(800, 0x45));
  fixture.socket.input.assign(packet.begin(), packet.begin() + 300);
  require(fixture.client.loop(), "partial packet closed the link");
  fixture.socket.broken = true;
  fixture.socket.input.insert(fixture.socket.input.end(), packet.begin() + 300, packet.end());
  require(fixture.client.loop() && callbacks == 0, "failed read dispatched or threw");
  require(!fixture.client.loop() && fixture.client.state() == MQTT_CONNECTION_LOST, "reset not noticed");
  fixture.socket.broken = false;
  require(reconnect(fixture), "reconnect failed");
  const std::vector<uint8_t> payload(50, 0x46);
  require(deliver(fixture, publish("in/fresh", payload), 7) && callbacks == 1 && receivedTopic == "in/fresh" &&
          receivedPayload == payload, "stale partial packet leaked into the next connection");
  ++cases;
}

// Remaining lengths of three and four bytes, drained across calls into the buffer itself, and
// streamed.
void longRemainingLengths() {
  for (const size_t size : {size_t{20000}, size_t{2100000}}) {
    for (const bool qos1 : {false, true}) {
      Fixture fixture{5};
      droppedTopic.clear(); droppedSize = 0;
      fixture.client.setDroppedCallback(dropped);
      fixture.client.setDrainLimit(4000000);
      const auto big = publish("long/len", std::vector<uint8_t>(size, 0x47), qos1);
      require((big[4] & 0x80) == 0 && (big[1] & big[2] & 0x80) && ((big[3] & 0x80) != 0) == (size > 2097151),
              "fixture remaining length size");
      require(deliver(fixture, big, 50000) && callbacks == 0 && droppedTopic == "long/len" && droppedSize == big.size(),
              "long remaining length not drained");
      if (qos1) require(fixture.socket.output == std::vector<uint8_t>({0x40, 2, 0, 7}), "drained QoS1 not acknowledged");
      if (size == 20000) {
        Fixture whole{5};
        whole.client.setDroppedCallback(dropped);
        whole.receive(big);
        whole.socket.reads = 0;
        require(whole.client.loop() && whole.socket.reads <= 8, "drained a few hundred bytes per read");
      }
      ++cases;
    }
  }
  Fixture streamed{5};
  Sink sink;
  streamed.client.setStream(sink);
  const std::vector<uint8_t> payload(20000, 0x48);
  require(deliver(streamed, publish("long/stream", payload), 3000) && sink.received == payload && callbacks == 1,
          "three-byte length not streamed");
  ++cases;
}

// Packets other than PUBLISH with a body are read to their end at any split and change nothing; an
// oversized one is skipped and the packet after it is handled in the same call.
void otherPacketsWithBodies() {
  const std::vector<uint8_t> suback{0x90, 0x03, 0x00, 0x02, 0x00}, unsuback{0xb0, 0x02, 0x00, 0x03};
  const auto next = publish("after/acks", {'a'});
  std::vector<uint8_t> stream(suback);
  stream.insert(stream.end(), unsuback.begin(), unsuback.end());
  stream.insert(stream.end(), next.begin(), next.end());
  for (size_t split = 1; split < stream.size(); ++split) {
    Fixture fixture{5};
    fixture.socket.input.assign(stream.begin(), stream.begin() + static_cast<std::ptrdiff_t>(split));
    require(fixture.client.loop(), "first part closed the link");
    fixture.socket.input.insert(fixture.socket.input.end(), stream.begin() + static_cast<std::ptrdiff_t>(split), stream.end());
    for (int i = 0; i < 3 && callbacks == 0; ++i) require(fixture.client.loop(), "acknowledgement closed the link");
    require(callbacks == 1 && receivedTopic == "after/acks" && fixture.socket.input.empty() && fixture.socket.output.empty(),
            "acknowledgements changed what followed");
  }
  ++cases;

  std::vector<uint8_t> big{0x90, 0xa8, 0x46};  // 9000-byte SUBACK body
  big.resize(big.size() + 9000, 0x01);
  for (const size_t chunk : {big.size() + next.size(), size_t{1000}}) {
    Fixture fixture{5};
    std::vector<uint8_t> both(big);
    both.insert(both.end(), next.begin(), next.end());
    require(deliver(fixture, both, chunk) && callbacks == 1 && receivedTopic == "after/acks", "skipped packet held up the next");
    ++cases;
  }
}

// A handler may send; the payload it was given stays intact.
PubSubClient* sender = nullptr;
bool payloadIntact = false;

void callbackSends() {
  Fixture fixture;
  sender = &fixture.client;
  payloadIntact = false;
  fixture.client.setCallback([](char* topic, uint8_t* payload, unsigned int length) {
    const std::string before(reinterpret_cast<char*>(payload), length), name(topic);
    sender->publish("cmd/result", "ok");
    sender->subscribe("more/#");
    sender->beginPublish("cmd/doc", 1, false);
    sender->write('x');
    payloadIntact = before == std::string(reinterpret_cast<char*>(payload), length) && name == topic;
  });
  fixture.receive(publish("cmd/draw", std::vector<uint8_t>(3400, 'd'), true));
  require(fixture.client.loop() && payloadIntact, "sending from the handler changed its payload");
  require(fixture.socket.output.size() > 4 &&
          std::vector<uint8_t>(fixture.socket.output.end() - 4, fixture.socket.output.end()) == std::vector<uint8_t>({0x40, 2, 0, 7}),
          "PUBACK after the handler's sends changed");
  ++cases;
}

// An oversized message drains across ticks and is dropped; past the drain limit the link closes as
// soon as the remaining length is known, without reading the body.
void oversizedAcrossTicks() {
  for (const bool qos1 : {false, true}) {
    Fixture fixture{5};
    droppedTopic.clear(); droppedSize = 0;
    fixture.client.setDroppedCallback(dropped);
    const auto big = publish("evcc/state", std::vector<uint8_t>(9800, 0x41), qos1);
    require(deliver(fixture, big, 700), "oversized packet across ticks disconnected");
    require(callbacks == 0 && droppedTopic == "evcc/state" && droppedSize == big.size(), "oversized packet not dropped");
    if (qos1) require(fixture.socket.output == std::vector<uint8_t>({0x40, 2, 0, 7}), "dropped QoS1 not acknowledged");
    require(deliver(fixture, publish("next", {'o', 'k'}), 3) && callbacks == 1 && receivedTopic == "next",
            "packet after a drained one lost");
    ++cases;
  }
  Fixture fixture{5};
  droppedTopic = "unset"; droppedSize = 0;
  fixture.client.setDroppedCallback([](const char* topic, uint32_t size) {
    droppedTopic = topic ? topic : "";
    droppedSize = size;
  });
  fixture.client.setDrainLimit(16384);
  const auto huge = publish("cam/snapshot", std::vector<uint8_t>(20000, 0x41));
  fixture.socket.input.assign(huge.begin(), huge.begin() + 4);
  require(!fixture.client.loop() && !fixture.socket.active, "huge packet header kept the link");
  require(callbacks == 0 && droppedTopic.empty() && droppedSize == huge.size(), "huge packet not reported");
  ++cases;
}

// A bad remaining length is rejected as soon as a fourth length byte still says more follow.
void malformedAcrossTicks() {
  Fixture fixture{5};
  require(deliver(fixture, {0x30, 0x80, 0x80}, 1), "partial remaining length rejected early");
  fixture.receive({0x80, 0x80});
  require(!fixture.client.loop() && !fixture.socket.active && callbacks == 0, "malformed remaining length accepted");
  ++cases;
  Fixture topic{5};
  require(deliver(topic, {0x30, 0x05}, 1), "header alone rejected");
  topic.receive({0x00, 0x09});
  require(!topic.client.loop() && !topic.socket.active && callbacks == 0, "topic longer than the packet accepted");
  ++cases;
}

void streamedAcrossTicks() {
  for (const size_t chunk : {size_t{37}, size_t{1}}) {
    Fixture fixture{5};
    Sink sink;
    fixture.client.setBufferSize(32);
    fixture.client.setStream(sink);
    const std::vector<uint8_t> payload(4096, 0x5a);
    require(deliver(fixture, publish("topic", payload, true), chunk) && sink.received == payload, "streamed payload across ticks changed");
    require(fixture.socket.output == std::vector<uint8_t>({0x40, 2, 0, 7}), "streamed QoS1 not acknowledged");
    ++cases;
  }
}

// CONNACK may arrive in pieces; pollConnect waits for the rest without blocking.
void connackAcrossTicks() {
  Socket socket;
  socket.input.clear();
  PubSubClient client{socket};
  client.setServer(IPAddress(127, 0, 0, 1), 1883);
  client.setSocketTimeout(5);
  require(client.beginConnect("split", nullptr, nullptr, nullptr, 0, false, nullptr, true), "CONNECT not sent");
  require(client.pollConnect(false) == 0, "CONNACK without bytes");
  socket.input = {0x20, 0x02};
  require(client.pollConnect(false) == 0, "half a CONNACK accepted");
  socket.input = {0x00, 0x00};
  require(client.pollConnect(false) == 1 && client.connected(), "split CONNACK refused");
  ++cases;
  Socket late;
  late.input.clear();
  PubSubClient expired{late};
  expired.setServer(IPAddress(127, 0, 0, 1), 1883);
  expired.setSocketTimeout(5);
  require(expired.beginConnect("late", nullptr, nullptr, nullptr, 0, false, nullptr, true), "CONNECT not sent");
  late.input = {0x20, 0x02, 0x00};
  require(expired.pollConnect(false) == 0 && expired.pollConnect(true) == -1, "expired half CONNACK accepted");
  require(expired.state() == MQTT_CONNECTION_TIMEOUT && !late.active, "expired CONNACK not a timeout");
  ++cases;

  // Traffic right behind CONNACK stays in the socket for loop().
  Fixture fixture;
  fixture.socket.stop();
  fixture.socket.input = {0x20, 0x02, 0x00, 0x00};
  const auto first = publish("right/after", {'r'});
  fixture.receive(first);
  require(fixture.client.beginConnect("eager", nullptr, nullptr, nullptr, 0, false, nullptr, true), "CONNECT not sent");
  require(fixture.client.pollConnect(false) == 1 && fixture.socket.input.size() == first.size(), "CONNACK read past its end");
  require(fixture.client.loop() && callbacks == 1 && receivedTopic == "right/after", "packet after CONNACK lost");
  ++cases;
}

// A packet ID with a high byte is acknowledged unswapped, also when reads return less than is
// available.
void shortReads() {
  Fixture fixture{5};
  fixture.socket.maxRead = 1;
  const std::vector<uint8_t> payload(300, 0x49);
  fixture.receive(publish("short/reads", payload, true, 0xabcd));
  fixture.receive(publish("two", {'2'}));
  for (int i = 0; i < 4 && callbacks < 2; ++i) require(fixture.client.loop(), "short reads closed the link");
  require(callbacks == 2 && receivedTopic == "two" && fixture.socket.input.empty(), "short reads lost a packet");
  require(fixture.socket.output == std::vector<uint8_t>({0x40, 2, 0xab, 0xcd}), "packet ID swapped");
  ++cases;
}

// Header, topic and packet ID that fill the buffer exactly leave no room in it to drain into.
void drainWithFullBuffer() {
  Fixture fixture{5};
  fixture.client.setBufferSize(32);
  droppedTopic.clear(); droppedSize = 0;
  fixture.client.setDroppedCallback(dropped);
  const std::string topic(25, 't');
  const auto packet = publish(topic, std::vector<uint8_t>(1000, 0x4a), true, 0x1234);
  require(deliver(fixture, packet, 300) && droppedTopic == topic && droppedSize == packet.size(), "full buffer drain");
  require(fixture.socket.output == std::vector<uint8_t>({0x40, 2, 0x12, 0x34}), "full buffer drain PUBACK");
  Fixture over{5};
  over.client.setBufferSize(32);
  over.receive(publish(std::string(26, 't'), std::vector<uint8_t>(100, 0x4a), true));
  require(!over.client.loop() && !over.socket.active, "topic past the buffer accepted");
  cases += 2;
}

// millis() wrapping around between two bytes is no stall. unsigned long is 64 bits on this host and
// 32 bits on the ESP32 and the TC002; either way the arithmetic is on the type's own wrap.
void clockWrap() {
  Fixture fixture{1};
  testMillis = ULONG_MAX - 400;
  const auto packet = publish("wrap", std::vector<uint8_t>(100, 0x4b));
  fixture.socket.input.assign(packet.begin(), packet.begin() + 30);
  require(fixture.client.loop(), "partial packet before the wrap");
  advance(800);
  require(fixture.client.loop(), "wrap read as a stall");
  advance(200);
  require(!fixture.client.loop() && fixture.client.state() == MQTT_READ_TIMEOUT, "stall across the wrap missed");
  testMillis = 0;
  ++cases;
}

// With a stream set, an oversized packet other than a PUBLISH is still skipped.
void streamedOversizedOther() {
  Fixture fixture{5};
  Sink sink;
  fixture.client.setBufferSize(32);
  fixture.client.setStream(sink);
  std::vector<uint8_t> big{0x90, 0xd8, 0x04};  // 600-byte SUBACK body
  big.resize(big.size() + 600, 0x01);
  fixture.receive(big);
  fixture.receive(publish("n", {'p', 'p', 'p'}));
  for (int i = 0; i < 3 && callbacks == 0; ++i) require(fixture.client.loop(), "oversized SUBACK closed the link");
  require(callbacks == 1 && receivedTopic == "n" && sink.received == std::vector<uint8_t>(3, 'p'), "packet after the SUBACK lost");
  ++cases;
}

// A handler may resize the buffer: no packet is half read while it runs.
PubSubClient* resizer = nullptr;

void resizeInCallback() {
  Fixture fixture;
  resizer = &fixture.client;
  fixture.client.setCallback([](char* topic, uint8_t* payload, unsigned int length) {
    message(topic, payload, length);
    resizer->setBufferSize(64);
  });
  fixture.receive(publish("a", std::vector<uint8_t>(10, 'a')));
  fixture.receive(publish("b", std::vector<uint8_t>(10, 'b')));
  for (int i = 0; i < 3 && callbacks < 2; ++i) require(fixture.client.loop(), "resize in the handler closed the link");
  require(callbacks == 2 && receivedTopic == "b" && fixture.socket.active, "packet after the resize lost");
  ++cases;
}

// Once the connection has ended, nothing of a half-read packet is left to reject: a resize before
// reconnecting keeps the state that says why the link went down.
void stateAfterLoss() {
  const auto packet = publish("in/half", std::vector<uint8_t>(500, 0x4c));
  Fixture lost{5};
  lost.socket.input.assign(packet.begin(), packet.begin() + 200);
  require(lost.client.loop(), "partial packet closed the link");
  lost.socket.active = false;
  require(!lost.client.loop() && lost.client.state() == MQTT_CONNECTION_LOST, "loss not noticed");
  require(lost.client.setBufferSize(4096) && lost.client.state() == MQTT_CONNECTION_LOST, "resize changed the loss state");
  ++cases;

  Fixture keepalive{5};
  keepalive.client.setKeepAlive(1);
  keepalive.socket.input.assign(packet.begin(), packet.begin() + 200);
  require(keepalive.client.loop(), "partial packet closed the link");
  advance(1001);
  require(keepalive.client.loop(), "no PINGREQ");
  advance(1001);
  require(!keepalive.client.loop() && keepalive.client.state() == MQTT_CONNECTION_TIMEOUT, "keepalive not timed out");
  require(keepalive.client.setBufferSize(4096) && keepalive.client.state() == MQTT_CONNECTION_TIMEOUT,
          "resize changed the keepalive state");
  ++cases;

  Socket late;
  late.input.clear();
  PubSubClient expired{late};
  expired.setServer(IPAddress(127, 0, 0, 1), 1883);
  expired.setSocketTimeout(5);
  require(expired.beginConnect("late", nullptr, nullptr, nullptr, 0, false, nullptr, true), "CONNECT not sent");
  late.input = {0x20, 0x02, 0x00};
  require(expired.pollConnect(true) == -1 && expired.setBufferSize(64) && expired.state() == MQTT_CONNECTION_TIMEOUT,
          "resize changed the CONNACK timeout state");
  ++cases;
}

// Random streams of PUBLISH, PINGRESP and SUBACK packets, in random pieces across calls, against
// what each packet must produce. Seeded, so a failure repeats.
void randomStreams() {
  std::mt19937 rng(161);
  struct Message { std::string topic; std::vector<uint8_t> payload; };
  static std::vector<Message> got;
  static std::vector<std::string> drops;
  for (int round = 0; round < 3000; ++round) {
    const uint16_t size = static_cast<uint16_t>(24 + rng() % 577);
    const bool streamed = rng() % 5 == 0;
    Fixture fixture{5};
    Sink sink;
    got.clear(); drops.clear();
    fixture.client.setBufferSize(size);
    if (streamed) fixture.client.setStream(sink);
    fixture.client.setCallback([](char* topic, uint8_t* payload, unsigned int length) {
      got.push_back({topic, std::vector<uint8_t>(payload, payload + length)});
    });
    fixture.client.setDroppedCallback([](const char* topic, uint32_t) { drops.push_back(topic ? topic : ""); });
    std::vector<uint8_t> wire, acks, sunk;
    std::vector<Message> expected;
    std::vector<std::string> expectedDrops;
    for (int packets = 1 + rng() % 8; packets > 0; --packets) {
      const unsigned kind = rng() % 6;
      if (kind == 0) {
        wire.insert(wire.end(), {0xd0, 0x00});
        continue;
      }
      if (kind == 1) {
        const size_t body = rng() % 300;
        wire.push_back(0x90);
        for (size_t rest = body; ; rest /= 128) {
          wire.push_back(static_cast<uint8_t>((rest % 128) | (rest >= 128 ? 128 : 0)));
          if (rest < 128) break;
        }
        wire.resize(wire.size() + body, 0x00);
        continue;
      }
      // One draw per statement: argument evaluation order differs between compilers.
      const size_t topicLength = 1 + rng() % 40;
      const char letter = static_cast<char>('a' + rng() % 26);
      const std::string topic(topicLength, letter);
      const size_t payloadLength = rng() % 900;
      const auto fill = static_cast<uint8_t>(rng());
      const std::vector<uint8_t> payload(payloadLength, fill);
      const bool qos1 = rng() & 1;
      const auto id = static_cast<uint16_t>(rng());
      const auto packet = publish(topic, payload, qos1, id);
      const size_t head = packet.size() - payload.size();
      if (head + 1 > size) break;  // rejected outright; covered by the malformed cases
      wire.insert(wire.end(), packet.begin(), packet.end());
      if (streamed) {
        sunk.insert(sunk.end(), payload.begin(), payload.end());
        expected.push_back({topic, std::vector<uint8_t>(payload.begin(), payload.begin() +
                                                       static_cast<std::ptrdiff_t>(std::min<size_t>(payload.size(), size - head)))});
      } else if (packet.size() <= size) {
        expected.push_back({topic, payload});
      } else {
        expectedDrops.push_back(topic);
      }
      if (qos1) acks.insert(acks.end(), {0x40, 2, static_cast<uint8_t>(id >> 8), static_cast<uint8_t>(id)});
    }
    bool open = true;
    for (size_t at = 0; open && at < wire.size();) {
      const size_t piece = std::min<size_t>(1 + rng() % 200, wire.size() - at);
      fixture.socket.input.insert(fixture.socket.input.end(), wire.begin() + static_cast<std::ptrdiff_t>(at),
                                  wire.begin() + static_cast<std::ptrdiff_t>(at + piece));
      at += piece;
      open = fixture.client.loop();
      advance(rng() % 3);
    }
    for (int i = 0; i < 50 && open && !fixture.socket.input.empty(); ++i) open = fixture.client.loop();
    open = open && fixture.client.loop();
    bool same = open && fixture.socket.active && fixture.socket.input.empty() && fixture.socket.output == acks &&
                drops == expectedDrops && got.size() == expected.size() && (!streamed || sink.received == sunk);
    for (size_t i = 0; same && i < got.size(); ++i)
      same = got[i].topic == expected[i].topic && got[i].payload == expected[i].payload;
    if (!same) {
      std::fprintf(stderr, "random stream %d differs (buffer %u, streamed %d)\n", round, size, streamed);
      require(false, "random stream differs from the expected packets");
    }
  }
  ++cases;
}

// Outgoing topics that do not fit the buffer are refused before anything is written.
void overlongOutgoing() {
  Fixture fixture;
  fixture.client.setBufferSize(64);
  const std::string topic(64, 't');
  const uint8_t byte = 'p';
  require(!fixture.client.beginPublish(topic.c_str(), 1, false), "beginPublish took an over-long topic");
  require(!fixture.client.publish_P(topic.c_str(), &byte, 1, false), "publish_P took an over-long topic");
  require(!fixture.client.publish_P("t", &byte, 268435454u, false), "publish_P took a five-byte remaining length");
  require(fixture.socket.output.empty(), "a refused packet was written");
  ++cases;
}
}

int main() {
  try {
    validPackets();
    invalidPackets();
    oversizedPackets();
    streamedPackets();
    splitPackets();
    everySplitPoint();
    chunkedReads();
    severalPackets();
    backlogBudget();
    disconnectInBatch();
    sendingDuringPartialPacket();
    stalledPackets();
    pingDuringPartialPacket();
    trickleBoundedByKeepalive();
    resizeDuringPartialPacket();
    brokenSocketMidPacket();
    longRemainingLengths();
    otherPacketsWithBodies();
    callbackSends();
    oversizedAcrossTicks();
    malformedAcrossTicks();
    streamedAcrossTicks();
    connackAcrossTicks();
    overlongOutgoing();
    shortReads();
    drainWithFullBuffer();
    clockWrap();
    streamedOversizedOther();
    resizeInCallback();
    stateAfterLoss();
    randomStreams();
    std::printf("MQTT parser: %u valid/malformed cases passed\n", cases);
    return 0;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "MQTT parser regression failed: %s (case %u)\n", error.what(), cases + 1);
    return 1;
  }
}
