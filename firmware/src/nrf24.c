#include "nrf24.h"
#include "config.h"
#include "hal.h"

enum { R_CONFIG = 0x00, R_EN_AA = 0x01, R_EN_RXADDR = 0x02, R_SETUP_AW = 0x03, R_SETUP_RETR = 0x04,
       R_RF_CH = 0x05, R_RF_SETUP = 0x06, R_STATUS = 0x07, R_RX_ADDR_P0 = 0x0A, R_TX_ADDR = 0x10,
       R_RX_PW_P0 = 0x11, R_FIFO_STATUS = 0x17, R_DYNPD = 0x1C, R_FEATURE = 0x1D,
       C_WRITE = 0x20, C_READ_RX = 0x61, C_WRITE_TX = 0xA0, C_FLUSH_TX = 0xE1, C_FLUSH_RX = 0xE2 };

/* CONFIG: only "packet received" pulls the interrupt pin, 16-bit checksum, powered up. */
#define CONFIG_TX 0x3E
#define CONFIG_RX 0x3F
#define RF_SETUP ((RF_RATE_1M ? 0x00 : 0x20) | RF_POWER << 1)

static const uint8_t freqs[NUM_CHANNELS] = CHANNEL_FREQS;

static void select(bool on)
{
    pin_write(PIN_NRF_CSN, !on);
}

static uint8_t command(uint8_t c)
{
    select(true);
    uint8_t s = hal_spi(c);
    select(false);
    return s;
}

static void write_reg(uint8_t r, uint8_t v)
{
    select(true);
    hal_spi(C_WRITE | r);
    hal_spi(v);
    select(false);
}

static uint8_t read_reg(uint8_t r)
{
    select(true);
    hal_spi(r);
    uint8_t v = hal_spi(0xFF);
    select(false);
    return v;
}

static void write_address(uint8_t r, uint8_t channel)
{
    static const uint8_t base[4] = { 0xD3, 0x5A, 0x96, 0xC5 };
    select(true);
    hal_spi(C_WRITE | r);
    hal_spi((uint8_t)(0x31 + channel * 0x13));     /* lowest byte first */
    for (int i = 0; i < 4; i++) hal_spi(base[i]);
    select(false);
}

void nrf_rest(void) { pin_write(PIN_NRF_CE, 0); }

void nrf_channel(uint8_t channel)
{
    nrf_rest();
    write_reg(R_RF_CH, freqs[channel]);
    write_address(R_RX_ADDR_P0, channel);
    write_address(R_TX_ADDR, channel);
    command(C_FLUSH_RX);
    command(C_FLUSH_TX);
    write_reg(R_STATUS, 0x70);
}

bool nrf_healthy(uint8_t channel)
{
    return read_reg(R_RF_CH) == freqs[channel] && read_reg(R_RF_SETUP) == RF_SETUP
        && read_reg(R_RX_PW_P0) == 32 && read_reg(R_EN_AA) == 0
        && (read_reg(R_CONFIG) & 0xFE) == CONFIG_TX;
}

bool nrf_init(uint8_t channel)
{
    nrf_rest();
    write_reg(R_CONFIG, CONFIG_RX);
    /* The radio's own crystal needs a few milliseconds to start. */
    for (int i = 0; i < 5; i++) hal_delay_us(1000);
    write_reg(R_EN_AA, 0);             /* one talker, many listeners: nobody can acknowledge */
    write_reg(R_EN_RXADDR, 1);
    write_reg(R_SETUP_AW, 3);
    write_reg(R_SETUP_RETR, 0);
    write_reg(R_RF_SETUP, RF_SETUP);
    write_reg(R_RX_PW_P0, 32);
    write_reg(R_DYNPD, 0);
    write_reg(R_FEATURE, 0);
    nrf_channel(channel);
    return nrf_healthy(channel);
}

void nrf_listen(void)
{
    nrf_rest();
    write_reg(R_CONFIG, CONFIG_RX);
    write_reg(R_STATUS, 0x70);
    pin_write(PIN_NRF_CE, 1);
}

void nrf_talk(void)
{
    nrf_rest();
    write_reg(R_CONFIG, CONFIG_TX);
    command(C_FLUSH_TX);
    command(C_FLUSH_RX);
    write_reg(R_STATUS, 0x70);
    /* CE stays high: a packet goes out as soon as it is written, and in between the radio falls
     * back to standby by itself, so it never transmits longer than one packet at a stretch. */
    pin_write(PIN_NRF_CE, 1);
}

void nrf_send(const uint8_t packet[32])
{
    if (read_reg(R_FIFO_STATUS) & 0x20) command(C_FLUSH_TX);   /* full: something is stuck */
    select(true);
    hal_spi(C_WRITE_TX);
    for (int i = 0; i < 32; i++) hal_spi(packet[i]);
    select(false);
}

bool nrf_receive(uint8_t packet[32])
{
    static uint8_t skipped;

    /* Trust the interrupt pin, but look by hand now and then in case it is not connected. */
    if (pin_read(PIN_NRF_IRQ) && ++skipped < 4) return false;
    skipped = 0;
    if (read_reg(R_FIFO_STATUS) & 1) {
        write_reg(R_STATUS, 0x40);
        return false;
    }
    select(true);
    hal_spi(C_READ_RX);
    for (int i = 0; i < 32; i++) packet[i] = hal_spi(0xFF);
    select(false);
    /* Clear the flag only when empty, so the pin keeps asking while packets wait. */
    if (read_reg(R_FIFO_STATUS) & 1) write_reg(R_STATUS, 0x40);
    return true;
}
