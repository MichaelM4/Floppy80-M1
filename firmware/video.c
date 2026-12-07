#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"
#include "defines.h"
#include "memory.h"
#include "video.h"

static uint8_t by_transfer_buffer[256];
static uint8_t hex_char[] = {"0123456789ABCDEF"};

///////////////////////////////////////////////////////////////////////////////
// fdc video card request is an ASCII hex sequence of byte values that is preceeded
// with a colon (:) and terminated with a carriage return.  It take the form
//
// : - start of frame character
// cc - two character command code for request
// ..... ASCII hex characters for the request parameters and data
// cs - two characters for the 2's compliment checksum
//      includes all byte values after the : and up to but not including the cs
// \r - charidge return (decimal 13)
///////////////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////////////////////////
uint8_t* EncodeByte(uint8_t* pby, uint8_t val)
{
    *pby = hex_char[val >> 4];
    ++pby;
    *pby = hex_char[val & 0x0F];
    ++pby;

    return pby;
}

///////////////////////////////////////////////////////////////////////////////
uint8_t* EncodeWord(uint8_t* pby, uint16_t val)
{
    *pby = hex_char[(val >> 12) & 0x0F];
    ++pby;
    *pby = hex_char[(val >> 8) & 0x0F];
    ++pby;
    *pby = hex_char[(val >> 4) & 0x0F];
    ++pby;
    *pby = hex_char[val & 0x0F];
    ++pby;

    return pby;
}

///////////////////////////////////////////////////////////////////////////////
// encodes a display text request in the following format
// (before ASCII hex encoding)
//
// :    - start of frame character (1-byte)
// c    - display line request code (1-byte)
// x    - X position on the display of the first character (1-byte)
// y    - X position on the display of the first character (1-byte)
// l    - number of characters to display (1-byte)
// c..c - characters to be displayed (len-bytes)
// cs   - 2's compilment checksum (1-byte)
// \r   - end of frame character (1-byte)
//
// all byte values after the start of frame and before the end of frame values
// are encoded into two ASCII hex digits
//
// returns the number of bytes in by_transfer_buffer to complete the request
//
uint16_t BuildDisplayTextRequest(uint16_t x, uint16_t y, uint8_t* src, uint8_t len)
{
    uint8_t* pby = by_transfer_buffer;
    uint8_t  cs;
    uint8_t  i;

    // verify buffer is large enough
    if (sizeof(by_transfer_buffer) < (12 + len * 2)) // 12 for :01xxyyllcs\r
    {
        return 0;
    }

    *pby = ':';
    ++pby;

    pby = EncodeByte(pby, 0x01);
    pby = EncodeByte(pby, x);
    pby = EncodeByte(pby, y);
    pby = EncodeByte(pby, len);

    cs  = 0x01;
    cs += x;
    cs += y;
    cs += len;

    for (i = 0; i < len; ++i)
    {
        cs += *src;
        pby = EncodeByte(pby, *src);
        ++src;
    }

    cs = ~cs + 1;

    pby = EncodeByte(pby, cs);
    *pby = '\r';
    ++pby;

    return (pby - by_transfer_buffer);
}

///////////////////////////////////////////////////////////////////////////////
uint16_t BuildStatusRequest(void)
{
    uint8_t* pby = by_transfer_buffer;
    uint8_t  cs;
    uint8_t  status = 0;

    // verify buffer is large enough
    if (sizeof(by_transfer_buffer) < 8) // 8 for :02sscs\r
    {
        return 0;
    }

    *pby = ':';
    ++pby;

	if (g_dwLedCount > 0)
	{
        status = 0x01;
	}
    else
	{
        status = 0x00;
	}
    
    pby = EncodeByte(pby, 0x02);
    pby = EncodeByte(pby, status);

    cs  = 0x02;
    cs += status;

    cs = ~cs + 1;

    pby = EncodeByte(pby, cs);
    *pby = '\r';
    ++pby;

    return (pby - by_transfer_buffer);
}

///////////////////////////////////////////////////////////////////////////////
int BuildNextVidRequest(void)
{
    static int state = 0;
    static int x = 0;
    static int y = 0;
    uint8_t*   pby;
    int        len = 0;

    switch (state)
    {
        case 0:
            pby = GetVideoMemoryPtr() + y * VID_CHAR_PER_LINE;
            len = BuildDisplayTextRequest(x, y, pby, VID_CHAR_PER_LINE);

            ++y;

            if (y >= VID_NUM_LINES)
            {
                y = 0;
                ++state;
            }

            break;

        case 1:
            len = BuildStatusRequest();
            ++state;
            break;

        default:
            state = 0;
            break;
    }

    return len;
}

///////////////////////////////////////////////////////////////////////////////
void ServiceVideoOutput(void)
{
    static int state = 0;
    static int len = 0;
    static int tx_index = 0;
    static int last_tx = 0;

    switch (state)
    {
        case 0:
            len      = BuildNextVidRequest();
            tx_index = 0;
            last_tx  = time_us_64();
            ++state;
            break;

        case 1:
            if ((time_us_64() - last_tx) < 10)
            {
                break;
            }

            if (spi_is_busy(spi0))
            {
                return;
            }

            if (tx_index < len)
            {
        	 	gpio_put(LED_PIN, 0);
                spi_write_blocking(spi0, by_transfer_buffer+tx_index, 1);
        	 	gpio_put(LED_PIN, 1);
                ++tx_index;
                last_tx = time_us_64();
            }
            else
            {
                ++state;
            }

            break;

        case 2:
            // give video module time to process previous request
            if ((time_us_64() - last_tx) < 1000)
            {
                break;
            }

            ++state;
            break;

        default:
            state = 0;
            break;
    }
}
