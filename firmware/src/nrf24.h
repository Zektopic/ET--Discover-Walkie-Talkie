/* Driver for the nRF24L01+ radio. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

bool nrf_init(uint8_t channel);        /* channel 0-7. false: no working radio found */
bool nrf_healthy(uint8_t channel);     /* quick check that the radio still has its settings */
void nrf_channel(uint8_t channel);     /* leaves the radio resting */
void nrf_listen(void);
void nrf_rest(void);                   /* low power, keeps settings, back on air in 0.13 ms */
void nrf_talk(void);
void nrf_send(const uint8_t packet[32]);
bool nrf_receive(uint8_t packet[32]);  /* false when nothing is waiting */
