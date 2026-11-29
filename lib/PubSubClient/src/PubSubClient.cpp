/*

  PubSubClient.cpp - A simple client for MQTT.
  Nick O'Leary
  http://knolleary.net
*/

#include "PubSubClient.h"
#include "Arduino.h"

PubSubClient::PubSubClient() {
    this->_state = MQTT_DISCONNECTED;
    this->_client = NULL;
    this->stream = NULL;
    setCallback(NULL);
    this->bufferSize = 0;
    setBufferSize(MQTT_MAX_PACKET_SIZE);
    setKeepAlive(MQTT_KEEPALIVE);
    setSocketTimeout(MQTT_SOCKET_TIMEOUT);
}

PubSubClient::PubSubClient(Client& client) {
    this->_state = MQTT_DISCONNECTED;
    setClient(client);
    this->stream = NULL;
    this->bufferSize = 0;
    setBufferSize(MQTT_MAX_PACKET_SIZE);
    setKeepAlive(MQTT_KEEPALIVE);
    setSocketTimeout(MQTT_SOCKET_TIMEOUT);
}

PubSubClient::PubSubClient(IPAddress addr, uint16_t port, Client& client) {
    this->_state = MQTT_DISCONNECTED;
    setServer(addr, port);
    setClient(client);
    this->stream = NULL;
    this->bufferSize = 0;
    setBufferSize(MQTT_MAX_PACKET_SIZE);
    setKeepAlive(MQTT_KEEPALIVE);
    setSocketTimeout(MQTT_SOCKET_TIMEOUT);
}
PubSubClient::PubSubClient(IPAddress addr, uint16_t port, Client& client, Stream& stream) {
    this->_state = MQTT_DISCONNECTED;
    setServer(addr,port);
    setClient(client);
    setStream(stream);
    this->bufferSize = 0;
    setBufferSize(MQTT_MAX_PACKET_SIZE);
    setKeepAlive(MQTT_KEEPALIVE);
    setSocketTimeout(MQTT_SOCKET_TIMEOUT);
}
PubSubClient::PubSubClient(IPAddress addr, uint16_t port, MQTT_CALLBACK_SIGNATURE, Client& client) {
    this->_state = MQTT_DISCONNECTED;
    setServer(addr, port);
    setCallback(callback);
    setClient(client);
    this->stream = NULL;
    this->bufferSize = 0;
    setBufferSize(MQTT_MAX_PACKET_SIZE);
    setKeepAlive(MQTT_KEEPALIVE);
    setSocketTimeout(MQTT_SOCKET_TIMEOUT);
}
PubSubClient::PubSubClient(IPAddress addr, uint16_t port, MQTT_CALLBACK_SIGNATURE, Client& client, Stream& stream) {
    this->_state = MQTT_DISCONNECTED;
    setServer(addr,port);
    setCallback(callback);
    setClient(client);
    setStream(stream);
    this->bufferSize = 0;
    setBufferSize(MQTT_MAX_PACKET_SIZE);
    setKeepAlive(MQTT_KEEPALIVE);
    setSocketTimeout(MQTT_SOCKET_TIMEOUT);
}

PubSubClient::PubSubClient(uint8_t *ip, uint16_t port, Client& client) {
    this->_state = MQTT_DISCONNECTED;
    setServer(ip, port);
    setClient(client);
    this->stream = NULL;
    this->bufferSize = 0;
    setBufferSize(MQTT_MAX_PACKET_SIZE);
    setKeepAlive(MQTT_KEEPALIVE);
    setSocketTimeout(MQTT_SOCKET_TIMEOUT);
}
PubSubClient::PubSubClient(uint8_t *ip, uint16_t port, Client& client, Stream& stream) {
    this->_state = MQTT_DISCONNECTED;
    setServer(ip,port);
    setClient(client);
    setStream(stream);
    this->bufferSize = 0;
    setBufferSize(MQTT_MAX_PACKET_SIZE);
    setKeepAlive(MQTT_KEEPALIVE);
    setSocketTimeout(MQTT_SOCKET_TIMEOUT);
}
PubSubClient::PubSubClient(uint8_t *ip, uint16_t port, MQTT_CALLBACK_SIGNATURE, Client& client) {
    this->_state = MQTT_DISCONNECTED;
    setServer(ip, port);
    setCallback(callback);
    setClient(client);
    this->stream = NULL;
    this->bufferSize = 0;
    setBufferSize(MQTT_MAX_PACKET_SIZE);
    setKeepAlive(MQTT_KEEPALIVE);
    setSocketTimeout(MQTT_SOCKET_TIMEOUT);
}
PubSubClient::PubSubClient(uint8_t *ip, uint16_t port, MQTT_CALLBACK_SIGNATURE, Client& client, Stream& stream) {
    this->_state = MQTT_DISCONNECTED;
    setServer(ip,port);
    setCallback(callback);
    setClient(client);
    setStream(stream);
    this->bufferSize = 0;
    setBufferSize(MQTT_MAX_PACKET_SIZE);
    setKeepAlive(MQTT_KEEPALIVE);
    setSocketTimeout(MQTT_SOCKET_TIMEOUT);
}

PubSubClient::PubSubClient(const char* domain, uint16_t port, Client& client) {
    this->_state = MQTT_DISCONNECTED;
    setServer(domain,port);
    setClient(client);
    this->stream = NULL;
    this->bufferSize = 0;
    setBufferSize(MQTT_MAX_PACKET_SIZE);
    setKeepAlive(MQTT_KEEPALIVE);
    setSocketTimeout(MQTT_SOCKET_TIMEOUT);
}
PubSubClient::PubSubClient(const char* domain, uint16_t port, Client& client, Stream& stream) {
    this->_state = MQTT_DISCONNECTED;
    setServer(domain,port);
    setClient(client);
    setStream(stream);
    this->bufferSize = 0;
    setBufferSize(MQTT_MAX_PACKET_SIZE);
    setKeepAlive(MQTT_KEEPALIVE);
    setSocketTimeout(MQTT_SOCKET_TIMEOUT);
}
PubSubClient::PubSubClient(const char* domain, uint16_t port, MQTT_CALLBACK_SIGNATURE, Client& client) {
    this->_state = MQTT_DISCONNECTED;
    setServer(domain,port);
    setCallback(callback);
    setClient(client);
    this->stream = NULL;
    this->bufferSize = 0;
    setBufferSize(MQTT_MAX_PACKET_SIZE);
    setKeepAlive(MQTT_KEEPALIVE);
    setSocketTimeout(MQTT_SOCKET_TIMEOUT);
}
PubSubClient::PubSubClient(const char* domain, uint16_t port, MQTT_CALLBACK_SIGNATURE, Client& client, Stream& stream) {
    this->_state = MQTT_DISCONNECTED;
    setServer(domain,port);
    setCallback(callback);
    setClient(client);
    setStream(stream);
    this->bufferSize = 0;
    setBufferSize(MQTT_MAX_PACKET_SIZE);
    setKeepAlive(MQTT_KEEPALIVE);
    setSocketTimeout(MQTT_SOCKET_TIMEOUT);
}

PubSubClient::~PubSubClient() {
  free(this->buffer);
  free(this->txBuffer);
}

boolean PubSubClient::connect(const char *id) {
    return connect(id,NULL,NULL,0,0,0,0,1);
}

boolean PubSubClient::connect(const char *id, const char *user, const char *pass) {
    return connect(id,user,pass,0,0,0,0,1);
}

boolean PubSubClient::connect(const char *id, const char* willTopic, uint8_t willQos, boolean willRetain, const char* willMessage) {
    return connect(id,NULL,NULL,willTopic,willQos,willRetain,willMessage,1);
}

boolean PubSubClient::connect(const char *id, const char *user, const char *pass, const char* willTopic, uint8_t willQos, boolean willRetain, const char* willMessage) {
    return connect(id,user,pass,willTopic,willQos,willRetain,willMessage,1);
}

boolean PubSubClient::connect(const char *id, const char *user, const char *pass, const char* willTopic, uint8_t willQos, boolean willRetain, const char* willMessage, boolean cleanSession) {
    if (!connected()) {
        if (!beginConnect(id,user,pass,willTopic,willQos,willRetain,willMessage,cleanSession)) {
            return false;
        }
        int result;
        while ((result = pollConnect(millis()-lastInActivity >= ((int32_t) this->socketTimeout*1000UL))) == 0) {
            yield();
        }
        return result > 0;
    }
    return true;
}

boolean PubSubClient::beginConnect(const char *id, const char *user, const char *pass, const char* willTopic, uint8_t willQos, boolean willRetain, const char* willMessage, boolean cleanSession) {
    int result = 0;

    if(_client->connected()) {
        result = 1;
    } else {
        if (domain != NULL) {
            result = _client->connect(this->domain, this->port);
        } else {
            result = _client->connect(this->ip, this->port);
        }
    }

    if (result != 1) {
        _state = MQTT_CONNECT_FAILED;
        return false;
    }

    nextMsgId = 1;
    resetPacket();
    // Leave room in the buffer for header and variable length field
    uint16_t length = MQTT_MAX_HEADER_SIZE;
    unsigned int j;

#if MQTT_VERSION == MQTT_VERSION_3_1
    uint8_t d[9] = {0x00,0x06,'M','Q','I','s','d','p', MQTT_VERSION};
#define MQTT_HEADER_VERSION_LENGTH 9
#elif MQTT_VERSION == MQTT_VERSION_3_1_1
    uint8_t d[7] = {0x00,0x04,'M','Q','T','T',MQTT_VERSION};
#define MQTT_HEADER_VERSION_LENGTH 7
#endif
    for (j = 0;j<MQTT_HEADER_VERSION_LENGTH;j++) {
        this->buffer[length++] = d[j];
    }

    uint8_t v;
    if (willTopic) {
        v = 0x04|(willQos<<3)|(willRetain<<5);
    } else {
        v = 0x00;
    }
    if (cleanSession) {
        v = v|0x02;
    }

    if(user != NULL) {
        v = v|0x80;

        if(pass != NULL) {
            v = v|(0x80>>1);
        }
    }
    this->buffer[length++] = v;

    this->buffer[length++] = ((this->keepAlive) >> 8);
    this->buffer[length++] = ((this->keepAlive) & 0xFF);

    CHECK_STRING_LENGTH(length,id)
    length = writeString(id,this->buffer,length);
    if (willTopic) {
        CHECK_STRING_LENGTH(length,willTopic)
        length = writeString(willTopic,this->buffer,length);
        CHECK_STRING_LENGTH(length,willMessage)
        length = writeString(willMessage,this->buffer,length);
    }

    if(user != NULL) {
        CHECK_STRING_LENGTH(length,user)
        length = writeString(user,this->buffer,length);
        if(pass != NULL) {
            CHECK_STRING_LENGTH(length,pass)
            length = writeString(pass,this->buffer,length);
        }
    }

    write(MQTTCONNECT,this->buffer,length-MQTT_MAX_HEADER_SIZE);

    lastInActivity = lastOutActivity = millis();
    return true;
}

int PubSubClient::pollConnect(boolean expired) {
    uint8_t llen;
    const int32_t len = readPacket(&llen);
    if (len == 0) {
        if (!expired) {
            return 0;
        }
        resetPacket();
        _state = MQTT_CONNECTION_TIMEOUT;
        _client->stop();
        return -1;
    }

    if (len == 4) {
        if (buffer[3] == 0) {
            lastInActivity = millis();
            pingOutstanding = false;
            _state = MQTT_CONNECTED;
            return 1;
        } else {
            _state = buffer[3];
        }
    }
    _client->stop();
    return -1;
}

// AWTRIX security patch: a rejected/truncated frame must never be reused as the
// beginning of another packet, or expose unchecked topic offsets to loop().
int32_t PubSubClient::rejectPacket(int state) {
    resetPacket();
    _state = state;
    _client->stop();
    return -1;
}

void PubSubClient::resetPacket() {
    rxStored = 0;
    rxHeader = 0;
    rxRemaining = rxBody = rxSkip = 0;
}

// Reads what has arrived of the current packet, never waiting for more: its stored length once it is
// complete, else 0, -1 once rejected or socketTimeout passes without a byte. Skipped packets are passed.
int32_t PubSubClient::readPacket(uint8_t* lengthLength) {
    const unsigned long now = millis();
    for (;;) {
        int ready;
        while ((rxHeader == 0 || rxBody < rxRemaining) && (ready = _client->available()) > 0) {
            if (rxHeader == 0) {
                // Fixed header and remaining length, never past this packet: every packet has the
                // type and at least one length byte, then one byte at a time.
                uint8_t head[2];
                const int got = _client->read(head, rxStored == 0 && ready >= 2 ? 2 : 1);
                if (got <= 0) break;
                rxLastByte = now;
                for (int i = 0; i < got && rxHeader == 0; i++) {
                    const uint8_t digit = head[i];
                    if (rxStored > 0) rxRemaining |= static_cast<uint32_t>(digit & 127) << (7 * (rxStored - 1));
                    this->buffer[rxStored++] = digit;
                    if (rxStored == 1 || (digit & 128) != 0) {
                        if (rxStored == 5 || rxStored >= this->bufferSize) {
                            // Invalid remaining length encoding - kill the connection
                            return rejectPacket();
                        }
                        continue;
                    }
                    rxHeader = rxStored;
                }
                if (rxHeader == 0) continue;
                const bool isPublish = (this->buffer[0]&0xF0) == MQTTPUBLISH;
                if (!this->stream && rxRemaining > static_cast<uint32_t>(this->bufferSize - rxStored) && rxRemaining > this->drainLimit) {
                    if (dropped) dropped(nullptr, rxRemaining + rxStored);
                    return rejectPacket();
                }
                if (isPublish) {
                    const uint8_t qos = this->buffer[0] & 0x06;
                    if (rxRemaining < 2 || qos > MQTTQOS1 || rxStored + 2u > this->bufferSize) return rejectPacket();
                }
                continue;
            }

            const bool isPublish = (this->buffer[0]&0xF0) == MQTTPUBLISH;
            // A PUBLISH topic length is checked before anything after it is read.
            uint32_t want = rxRemaining - rxBody;
            if (isPublish && rxBody < 2) want = 2 - rxBody;
            if (want > static_cast<uint32_t>(ready)) want = ready;
            uint8_t discard[256];
            uint8_t* into = discard;
            uint32_t room = sizeof(discard);
            if (rxStored < this->bufferSize) {
                into = this->buffer + rxStored;
                room = this->bufferSize - rxStored;
            } else if (!this->stream) {
                // The rest of an oversized packet is dropped, so it is read over the payload stored so
                // far; the header, topic and packet ID stay for dropped() and the PUBACK.
                const uint32_t keep = rxHeader + (isPublish ? rxSkip + 2 : 0);
                if (keep < this->bufferSize) {
                    into = this->buffer + keep;
                    room = this->bufferSize - keep;
                }
            }
            if (want > room) want = room;
            const int got = _client->read(into, want);
            if (got <= 0) break;
            rxLastByte = now;
            if (this->stream && isPublish) {
                // Payload bytes only: the topic and packet ID end at body offset rxSkip + 2.
                const uint32_t first = rxBody < rxSkip + 2 ? rxSkip + 2 - rxBody : 0;
                if (first < static_cast<uint32_t>(got)) this->stream->write(into + first, got - first);
            }
            if (rxStored < this->bufferSize) rxStored += got;
            rxBody += got;
            if (isPublish && rxBody == 2 && rxSkip == 0) {
                const uint8_t llen = rxHeader - 1;
                uint32_t skip = (this->buffer[llen+1]<<8)+this->buffer[llen+2];
                // Topic, optional packet identifier and NUL insertion must all fit the
                // declared frame and stored buffer, including when payloads stream out.
                const bool qos1 = (this->buffer[0] & 0x06) == MQTTQOS1;
                const uint32_t required = 2u + skip + (qos1 ? 2u : 0u);
                if (skip == 0 || required > rxRemaining || required + llen + 1u > this->bufferSize)
                    return rejectPacket();
                if (qos1) {
                    // skip message id
                    skip += 2;
                }
                rxSkip = skip;
            }
        }

        if (rxStored == 0) return 0;
        if (rxHeader == 0 || rxBody < rxRemaining) {
            if (now - rxLastByte >= this->socketTimeout * 1000UL) return rejectPacket(MQTT_READ_TIMEOUT);
            return 0;
        }

        *lengthLength = rxHeader - 1;
        const bool isPublish = (this->buffer[0]&0xF0) == MQTTPUBLISH;
        const uint32_t len = rxStored;
        const uint32_t idx = rxHeader + rxRemaining;
        resetPacket();
        this->oversize = 0;
        if (!this->stream && idx > this->bufferSize) {
            // Nothing in an oversized packet other than a PUBLISH is needed: go on with the next.
            if (!isPublish) continue;
            this->oversize = idx;
        }
        return len;
    }
}

boolean PubSubClient::loop() {
    if (connected()) {
        unsigned long t = millis();
        if ((t - lastInActivity > this->keepAlive*1000UL) || (t - lastOutActivity > this->keepAlive*1000UL)) {
            if (pingOutstanding) {
                resetPacket();
                this->_state = MQTT_CONNECTION_TIMEOUT;
                _client->stop();
                return false;
            } else {
                const uint8_t ping[2] = {MQTTPINGREQ, 0};
                _client->write(ping,2);
                lastOutActivity = t;
                lastInActivity = t;
                pingOutstanding = true;
            }
        }
        // A backlog is worked off within MQTT_LOOP_MILLIS, so the PINGRESP behind it is not left
        // waiting until the keepalive runs out.
        for (;;) {
            uint8_t llen;
            const int32_t result = readPacket(&llen);
            if (result < 0) {
                // readPacket has closed the connection
                return false;
            }
            if (result == 0) {
                break;
            }
            const uint32_t len = result;
            uint16_t msgId = 0;
            uint8_t *payload;
            lastInActivity = t;
            uint8_t type = this->buffer[0]&0xF0;
            if (type == MQTTPUBLISH) {
                const uint32_t header = static_cast<uint32_t>(llen) + 3u;
                if (len < header) { rejectPacket(); return false; }
                const uint16_t topicLength = (this->buffer[llen+1]<<8)+this->buffer[llen+2];
                const uint32_t required = header + topicLength +
                    ((this->buffer[0]&0x06) == MQTTQOS1 ? 2u : 0u);
                if (topicLength == 0 || required > len) { rejectPacket(); return false; }
                uint16_t tl = topicLength;
                memmove(this->buffer+llen+2,this->buffer+llen+3,tl); /* move topic inside buffer 1 byte to front */
                this->buffer[llen+2+tl] = 0; /* end the topic as a 'C' string with \x00 */
                char *topic = (char*) this->buffer+llen+2;
                // msgId only present for QOS>0
                const bool qos1 = (this->buffer[0]&0x06) == MQTTQOS1;
                if (qos1) msgId = (this->buffer[llen+3+tl]<<8)+this->buffer[llen+3+tl+1];
                payload = this->buffer+llen+3+tl+(qos1 ? 2 : 0);
                if (this->oversize) {
                    if (dropped) dropped(topic, this->oversize);
                } else if (callback) {
                    callback(topic,payload,len-llen-3-tl-(qos1 ? 2 : 0));
                }
                if (qos1) {
                    const uint8_t ack[4] = {MQTTPUBACK, 2, static_cast<uint8_t>(msgId >> 8), static_cast<uint8_t>(msgId & 0xFF)};
                    _client->write(ack,4);
                    lastOutActivity = t;
                }
            } else if (type == MQTTPINGREQ) {
                const uint8_t pong[2] = {MQTTPINGRESP, 0};
                _client->write(pong,2);
            } else if (type == MQTTPINGRESP) {
                pingOutstanding = false;
            }
            if (millis() - t >= MQTT_LOOP_MILLIS || _state != MQTT_CONNECTED) {
                break;
            }
        }
        return true;
    }
    return false;
}

boolean PubSubClient::publish(const char* topic, const char* payload) {
    return publish(topic,(const uint8_t*)payload, payload ? strnlen(payload, this->bufferSize) : 0,false);
}

boolean PubSubClient::publish(const char* topic, const char* payload, boolean retained) {
    return publish(topic,(const uint8_t*)payload, payload ? strnlen(payload, this->bufferSize) : 0,retained);
}

boolean PubSubClient::publish(const char* topic, const uint8_t* payload, unsigned int plength) {
    return publish(topic, payload, plength, false);
}

boolean PubSubClient::publish(const char* topic, const uint8_t* payload, unsigned int plength, boolean retained) {
    if (connected()) {
        if (this->bufferSize < MQTT_MAX_HEADER_SIZE + 2+strnlen(topic, this->bufferSize) + plength) {
            // Too long
            return false;
        }
        uint8_t* buf = txSpace(MQTT_MAX_HEADER_SIZE + 2 + strnlen(topic, this->bufferSize) + plength);
        if (!buf) {
            return false;
        }
        // Leave room in the buffer for header and variable length field
        uint16_t length = MQTT_MAX_HEADER_SIZE;
        length = writeString(topic,buf,length);

        // Add payload
        uint16_t i;
        for (i=0;i<plength;i++) {
            buf[length++] = payload[i];
        }

        // Write the header
        uint8_t header = MQTTPUBLISH;
        if (retained) {
            header |= 1;
        }
        return write(header,buf,length-MQTT_MAX_HEADER_SIZE);
    }
    return false;
}

boolean PubSubClient::publish_P(const char* topic, const char* payload, boolean retained) {
    return publish_P(topic, (const uint8_t*)payload, payload ? strnlen(payload, this->bufferSize) : 0, retained);
}

boolean PubSubClient::publish_P(const char* topic, const uint8_t* payload, unsigned int plength, boolean retained) {
    uint8_t llen = 0;
    uint8_t digit;
    unsigned int rc = 0;
    uint16_t tlen;
    unsigned int pos = 0;
    unsigned int i;
    uint8_t header;
    unsigned int len;
    int expectedLength;

    if (!connected()) {
        return false;
    }

    tlen = strnlen(topic, this->bufferSize);
    // The remaining length has four bytes at most.
    if (this->bufferSize < MQTT_MAX_HEADER_SIZE + 2 + tlen || plength > 268435455u - 2u - tlen) {
        // Too long
        return false;
    }
    uint8_t* buf = txSpace(MQTT_MAX_HEADER_SIZE + 2 + tlen);
    if (!buf) {
        return false;
    }

    header = MQTTPUBLISH;
    if (retained) {
        header |= 1;
    }
    buf[pos++] = header;
    len = plength + 2 + tlen;
    do {
        digit = len  & 127; //digit = len %128
        len >>= 7; //len = len / 128
        if (len > 0) {
            digit |= 0x80;
        }
        buf[pos++] = digit;
        llen++;
    } while(len>0);

    pos = writeString(topic,buf,pos);

    rc += _client->write(buf,pos);

    for (i=0;i<plength;i++) {
        rc += _client->write((char)pgm_read_byte_near(payload + i));
    }

    lastOutActivity = millis();

    expectedLength = 1 + llen + 2 + tlen + plength;

    return (rc == expectedLength);
}

boolean PubSubClient::beginPublish(const char* topic, unsigned int plength, boolean retained) {
    if (connected()) {
        const size_t tlen = strnlen(topic, this->bufferSize);
        if (this->bufferSize < MQTT_MAX_HEADER_SIZE + 2 + tlen) {
            // Too long
            return false;
        }
        uint8_t* buf = txSpace(MQTT_MAX_HEADER_SIZE + 2 + tlen);
        if (!buf) {
            return false;
        }
        // Send the header and variable length field
        uint16_t length = MQTT_MAX_HEADER_SIZE;
        length = writeString(topic,buf,length);
        uint8_t header = MQTTPUBLISH;
        if (retained) {
            header |= 1;
        }
        size_t hlen = buildHeader(header, buf, plength+length-MQTT_MAX_HEADER_SIZE);
        uint16_t rc = _client->write(buf+(MQTT_MAX_HEADER_SIZE-hlen),length-(MQTT_MAX_HEADER_SIZE-hlen));
        lastOutActivity = millis();
        return (rc == (length-(MQTT_MAX_HEADER_SIZE-hlen)));
    }
    return false;
}

int PubSubClient::endPublish() {
 return 1;
}

size_t PubSubClient::write(uint8_t data) {
    lastOutActivity = millis();
    return _client->write(data);
}

size_t PubSubClient::write(const uint8_t *buffer, size_t size) {
    lastOutActivity = millis();
    return _client->write(buffer,size);
}

size_t PubSubClient::buildHeader(uint8_t header, uint8_t* buf, uint16_t length) {
    uint8_t lenBuf[4];
    uint8_t llen = 0;
    uint8_t digit;
    uint8_t pos = 0;
    uint16_t len = length;
    do {

        digit = len  & 127; //digit = len %128
        len >>= 7; //len = len / 128
        if (len > 0) {
            digit |= 0x80;
        }
        lenBuf[pos++] = digit;
        llen++;
    } while(len>0);

    buf[4-llen] = header;
    for (int i=0;i<llen;i++) {
        buf[MQTT_MAX_HEADER_SIZE-llen+i] = lenBuf[i];
    }
    return llen+1; // Full header size is variable length bit plus the 1-byte fixed header
}

boolean PubSubClient::write(uint8_t header, uint8_t* buf, uint16_t length) {
    uint16_t rc;
    uint8_t hlen = buildHeader(header, buf, length);

#ifdef MQTT_MAX_TRANSFER_SIZE
    uint8_t* writeBuf = buf+(MQTT_MAX_HEADER_SIZE-hlen);
    uint16_t bytesRemaining = length+hlen;  //Match the length type
    uint8_t bytesToWrite;
    boolean result = true;
    while((bytesRemaining > 0) && result) {
        bytesToWrite = (bytesRemaining > MQTT_MAX_TRANSFER_SIZE)?MQTT_MAX_TRANSFER_SIZE:bytesRemaining;
        rc = _client->write(writeBuf,bytesToWrite);
        result = (rc == bytesToWrite);
        bytesRemaining -= rc;
        writeBuf += rc;
    }
    return result;
#else
    rc = _client->write(buf+(MQTT_MAX_HEADER_SIZE-hlen),length+hlen);
    lastOutActivity = millis();
    return (rc == hlen+length);
#endif
}

boolean PubSubClient::subscribe(const char* topic) {
    return subscribe(topic, 0);
}

boolean PubSubClient::subscribe(const char* topic, uint8_t qos) {
    size_t topicLength = strnlen(topic, this->bufferSize);
    if (topic == 0) {
        return false;
    }
    if (qos > 1) {
        return false;
    }
    if (this->bufferSize < 9 + topicLength) {
        // Too long
        return false;
    }
    if (connected()) {
        uint8_t* buf = txSpace(10 + topicLength);
        if (!buf) {
            return false;
        }
        // Leave room in the buffer for header and variable length field
        uint16_t length = MQTT_MAX_HEADER_SIZE;
        nextMsgId++;
        if (nextMsgId == 0) {
            nextMsgId = 1;
        }
        buf[length++] = (nextMsgId >> 8);
        buf[length++] = (nextMsgId & 0xFF);
        length = writeString((char*)topic, buf,length);
        buf[length++] = qos;
        return write(MQTTSUBSCRIBE|MQTTQOS1,buf,length-MQTT_MAX_HEADER_SIZE);
    }
    return false;
}

boolean PubSubClient::unsubscribe(const char* topic) {
	size_t topicLength = strnlen(topic, this->bufferSize);
    if (topic == 0) {
        return false;
    }
    if (this->bufferSize < 9 + topicLength) {
        // Too long
        return false;
    }
    if (connected()) {
        uint8_t* buf = txSpace(9 + topicLength);
        if (!buf) {
            return false;
        }
        uint16_t length = MQTT_MAX_HEADER_SIZE;
        nextMsgId++;
        if (nextMsgId == 0) {
            nextMsgId = 1;
        }
        buf[length++] = (nextMsgId >> 8);
        buf[length++] = (nextMsgId & 0xFF);
        length = writeString(topic, buf,length);
        return write(MQTTUNSUBSCRIBE|MQTTQOS1,buf,length-MQTT_MAX_HEADER_SIZE);
    }
    return false;
}

void PubSubClient::disconnect() {
    const uint8_t bye[2] = {MQTTDISCONNECT, 0};
    _client->write(bye,2);
    resetPacket();
    _state = MQTT_DISCONNECTED;
    _client->flush();
    _client->stop();
    lastInActivity = lastOutActivity = millis();
}

uint16_t PubSubClient::writeString(const char* string, uint8_t* buf, uint16_t pos) {
    const char* idp = string;
    uint16_t i = 0;
    pos += 2;
    while (*idp) {
        buf[pos++] = *idp++;
        i++;
    }
    buf[pos-i-2] = (i >> 8);
    buf[pos-i-1] = (i & 0xFF);
    return pos;
}

uint8_t* PubSubClient::txSpace(size_t size) {
    if (size > this->txBufferSize) {
        // Most topics fit the first allocation, so it is not grown a few bytes at a time.
        if (size < 128) {
            size = 128;
        }
        uint8_t* grown = (uint8_t*)realloc(this->txBuffer, size);
        if (grown == NULL) {
            return NULL;
        }
        this->txBuffer = grown;
        this->txBufferSize = size;
    }
    return this->txBuffer;
}


boolean PubSubClient::connected() {
    boolean rc;
    if (_client == NULL ) {
        rc = false;
    } else {
        rc = (int)_client->connected();
        if (!rc) {
            if (this->_state == MQTT_CONNECTED) {
                resetPacket();
                this->_state = MQTT_CONNECTION_LOST;
                _client->flush();
                _client->stop();
            }
        } else {
            return this->_state == MQTT_CONNECTED;
        }
    }
    return rc;
}

PubSubClient& PubSubClient::setServer(uint8_t * ip, uint16_t port) {
    IPAddress addr(ip[0],ip[1],ip[2],ip[3]);
    return setServer(addr,port);
}

PubSubClient& PubSubClient::setServer(IPAddress ip, uint16_t port) {
    this->ip = ip;
    this->port = port;
    this->domain = NULL;
    return *this;
}

PubSubClient& PubSubClient::setServer(const char * domain, uint16_t port) {
    this->domain = domain;
    this->port = port;
    return *this;
}

PubSubClient& PubSubClient::setCallback(MQTT_CALLBACK_SIGNATURE) {
    this->callback = callback;
    return *this;
}

PubSubClient& PubSubClient::setDroppedCallback(void (*dropped)(const char* topic, uint32_t size)) {
    this->dropped = dropped;
    return *this;
}

PubSubClient& PubSubClient::setDrainLimit(uint32_t bytes) {
    this->drainLimit = bytes;
    return *this;
}

PubSubClient& PubSubClient::setClient(Client& client){
    this->_client = &client;
    return *this;
}

PubSubClient& PubSubClient::setStream(Stream& stream){
    this->stream = &stream;
    return *this;
}

int PubSubClient::state() {
    return this->_state;
}

boolean PubSubClient::setBufferSize(uint16_t size) {
    if (size == 0) {
        // Cannot set it back to 0
        return false;
    }
    if (this->rxStored != 0) {
        // The bytes of a half-read packet were checked against the old size, and the rest of the
        // stream cannot be found again without them.
        rejectPacket();
    }
    if (this->bufferSize == 0) {
        this->buffer = (uint8_t*)malloc(size);
    } else {
        uint8_t* newBuffer = (uint8_t*)realloc(this->buffer, size);
        if (newBuffer != NULL) {
            this->buffer = newBuffer;
        } else {
            return false;
        }
    }
    this->bufferSize = size;
    return (this->buffer != NULL);
}

uint16_t PubSubClient::getBufferSize() {
    return this->bufferSize;
}
PubSubClient& PubSubClient::setKeepAlive(uint16_t keepAlive) {
    this->keepAlive = keepAlive;
    return *this;
}
PubSubClient& PubSubClient::setSocketTimeout(uint16_t timeout) {
    this->socketTimeout = timeout;
    return *this;
}
