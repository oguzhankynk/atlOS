/**
 * @file pit.cpp
 * @author Oguzhan KAYNAK ()
 * @brief Implemantation for interfacing with the the (Intel 8253/8254) Programmable Interval Timer (PIT)
 *
 * Copyright © 2024 Oguzhan KAYNAK
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the “Software”), to deal in the Software
 * without  restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
 * persons to whom the Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
 * PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 * OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 */

#include <arch/x86_64/io/ioport.hpp>
#include <drivers/pit.hpp>
#include <stdio.h>

namespace Kernel::Drivers {

static constexpr uint64_t pitBaseFrequency = 1193182ULL;

static constexpr uint16_t pitChannel0 = 0x40;
static constexpr uint16_t pitChannel1 = 0x41;
static constexpr uint16_t pitChannel2 = 0x42;
static constexpr uint16_t pitCommandPort = 0x43;

/**
 * @brief Select channel
 */
enum class PITChannel : uint8_t {
    Channel0 = 0b00 << 6, /**< Channel 0 */
    Channel1 = 0b01 << 6, /**< Channel 1 */
    Channel2 = 0b10 << 6, /**< Channel 2 */
    ReadBack = 0b11 << 6 /**< Read-back command (8254 only) */
};

/**
 * @brief Access mode
 */
enum class PITAccessMode : uint8_t {
    LatchCount = 0b00 << 4, /**< Latch count value */
    LobyteOnly = 0b01 << 4, /**< Access low byte only */
    HibyteOnly = 0b10 << 4, /**< Access high byte only */
    LobyteHibyte = 0b11 << 4 /**< Access low byte, then high byte */
};

/**
 * @brief Operating mode
 */
enum class PITOperatingMode : uint8_t {
    Mode0 = 0b000 << 1, /**< Interrupt on terminal count */
    Mode1 = 0b001 << 1, /**< Hardware re-triggerable one-shot */
    Mode2 = 0b010 << 1, /**< Rate generator */
    Mode3 = 0b011 << 1, /**< Square wave generator */
    Mode4 = 0b100 << 1, /**< Software triggered strobe */
    Mode5 = 0b101 << 1, /**< Hardware triggered strobe */
    Mode2Alt = 0b110 << 1, /**< Rate generator (same as 010) */
    Mode3Alt = 0b111 << 1 /**< Square wave generator (same as 011) */
};

/**
 * @brief Binary Coded Decimal (BCD) mode
 */

enum class PITBCDMode : uint8_t {
    Binary = 0b0, /**< 16-bit binary */
    BCD = 0b1 /**< Four-digit BCD */
};

/**
 * @brief Control word for the PIT
 */
struct PITControlWord {
    PITChannel channel;
    PITAccessMode accessMode;
    PITOperatingMode operatingMode;
    PITBCDMode bcdMode;

    uint8_t toByte() const
    {
        return static_cast<uint8_t>(channel) | static_cast<uint8_t>(accessMode) | static_cast<uint8_t>(operatingMode) | static_cast<uint8_t>(bcdMode);
    }
};

PIT::PIT(InterruptController& controller)
    : m_controller(controller)
{
}

bool PIT::start(uint32_t periodNs, TickHandler handler, void* arg)
{
    uint64_t divisor = (pitBaseFrequency * periodNs) / 1000000000ULL;

    // 0 would mean 65536 to the hardware; keep the period explicit instead
    if (divisor == 0 || divisor > 0xFFFF) {
        printf("PIT: period of %u ns is not supported\n", periodNs);
        return false;
    }

    if (!m_controller.attach(Irq::Timer, handler, arg)) {
        printf("PIT: can not attach the timer IRQ\n");
        return false;
    }

    // Channel 0, low byte then high byte, square wave, binary
    PITControlWord cmd {
        PITChannel::Channel0,
        PITAccessMode::LobyteHibyte,
        PITOperatingMode::Mode3,
        PITBCDMode::Binary
    };

    printf("PIT: period %u ns, divisor %u\n", periodNs, static_cast<uint32_t>(divisor));

    IOPort::outportb(pitCommandPort, cmd.toByte());
    IOPort::outportb(pitChannel0, static_cast<uint8_t>(divisor & 0xFF));
    IOPort::outportb(pitChannel0, static_cast<uint8_t>((divisor >> 8) & 0xFF));

    m_controller.unmask(Irq::Timer);
    return true;
}

// Port 0x61 (the keyboard controller's port B): bit 0 gates channel 2, bit 1
// drives the speaker from it, bit 5 reads channel 2's output back
static constexpr uint16_t portB = 0x61;
static constexpr uint8_t portBGate2 = 1 << 0;
static constexpr uint8_t portBSpeaker = 1 << 1;
static constexpr uint8_t portBOutput2 = 1 << 5;

bool pitBusyWait(uint32_t microseconds)
{
    uint64_t count = (pitBaseFrequency * microseconds) / 1000000ULL;
    if (count == 0 || count > 0xFFFF)
        return false;

    // Gate on, speaker off
    uint8_t saved = IOPort::inportb(portB);
    IOPort::outportb(portB, (saved & ~portBSpeaker) | portBGate2);

    // Mode 0: the output goes low when the count is written, high when it reaches 0
    PITControlWord cmd {
        PITChannel::Channel2,
        PITAccessMode::LobyteHibyte,
        PITOperatingMode::Mode0,
        PITBCDMode::Binary
    };
    IOPort::outportb(pitCommandPort, cmd.toByte());
    IOPort::outportb(pitChannel2, static_cast<uint8_t>(count & 0xFF));
    IOPort::outportb(pitChannel2, static_cast<uint8_t>((count >> 8) & 0xFF));

    // Each port read takes about a microsecond: this bounds the wait far above 55 ms
    bool done = false;
    for (uint32_t i = 0; i < 10000000 && !done; i++)
        done = IOPort::inportb(portB) & portBOutput2;

    IOPort::outportb(portB, saved);
    return done;
}

} // namespace Kernel::Drivers
