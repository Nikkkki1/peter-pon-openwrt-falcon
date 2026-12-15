/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, GPIO Module - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_GPIO_INTERNAL GPIO Module - Internal
   @{
*/

#include "drv_optic_api.h"
#include "drv_optic_register.h"
#include "drv_optic_ll_gpio.h"

#if defined(LINUX)
#ifdef __KERNEL__
#include <linux/gpio.h>
#include <linux/gpio/driver.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/err.h>
#include <linux/mutex.h>
#endif
#endif
#ifdef OPTIC_LIBRARY
#include <gpio.h>
#endif

#ifdef OPTIC_SIMULATION
#undef OPTIC_GPIO
#define OPTIC_GPIO INACTIVE
#endif

extern struct optic_irq_table * optic_irq_tbl;

static int optic_sd_gpio_claimed = -1;

/**
   Initialisate GPIO pins.

   \return
   - OPTIC_STATUS_OK - no errors,
   - OPTIC_STATUS_ERR - error occurs
*/
void optic_gpio_set ( const uint8_t pin, const uint8_t dir )
{
	if (dir == 1)
		(void) gpio_direction_input ( pin );
	else
		(void) gpio_direction_output ( pin, 0 );
}


uint8_t optic_rx_los_host_disable = OPTIC_RX_LOS_HOST_DISABLED;

static uint8_t optic_rx_los_host_want = 1;

/** false until optic_init has gpio_request()ed pin 3. Without it an insmod-time parameter
    write would touch a GPIO nobody owns — the exact defect drv_optic_linux.c's patch-920
    comment records for the open-coded request it replaced. */
static bool optic_rx_los_host_claimed;

static DEFINE_MUTEX(optic_rx_los_host_lock);

static noinline void optic_rx_los_host_drive ( void )
{
	if (!optic_rx_los_host_claimed)
		return;

	optic_gpio_set ( OPTIC_GPIO_PIN_RX_LOS,
			 (optic_rx_los_host_disable == OPTIC_RX_LOS_HOST_ENABLED) ?
			 optic_rx_los_host_want : 0 );
}

void optic_rx_los_host_pin_set ( const uint8_t assert )
{
	mutex_lock ( &optic_rx_los_host_lock );
	optic_rx_los_host_want = assert;
	optic_rx_los_host_drive ();
	mutex_unlock ( &optic_rx_los_host_lock );
}

void optic_rx_los_host_pin_claimed ( void )
{
	mutex_lock ( &optic_rx_los_host_lock );
	optic_rx_los_host_claimed = true;
	if (optic_rx_los_host_disable != OPTIC_RX_LOS_HOST_ENABLED)
		optic_rx_los_host_drive ();
	mutex_unlock ( &optic_rx_los_host_lock );
}

void optic_rx_los_host_pin_release ( void )
{
	mutex_lock ( &optic_rx_los_host_lock );
	if (optic_rx_los_host_claimed) {
		optic_rx_los_host_claimed = false;
		optic_gpio_free ( OPTIC_GPIO_PIN_RX_LOS );
	}
	mutex_unlock ( &optic_rx_los_host_lock );
}

enum optic_errorcode optic_rx_los_host_disable_set ( const uint8_t disable )
{
	if (disable > OPTIC_RX_LOS_HOST_DISABLED)
		return OPTIC_STATUS_POOR;

	mutex_lock ( &optic_rx_los_host_lock );
	optic_rx_los_host_disable = disable;
	/* re-drive from the CURRENT latch, so the host sees the new policy at once: switching
	   to ENABLED with the fibre already down asserts immediately rather than waiting for
	   the next LOS edge, which fibre-less would never come. */
	optic_rx_los_host_drive ();
	mutex_unlock ( &optic_rx_los_host_lock );

	return OPTIC_STATUS_OK;
}


static bool optic_gpio_held_as ( const uint8_t pin, const char *label )
{
	struct gpio_desc *desc = gpio_to_desc ( pin );
	struct gpio_device *gdev;
	struct gpio_chip *gc;
	char *owner;
	bool ours;

	if ((desc == NULL) || (label == NULL))
		return false;
	gdev = gpiod_to_gpio_device ( desc );
	gc = gpiod_to_chip ( desc );
	if ((gdev == NULL) || (gc == NULL))
		return false;
	owner = gpiochip_dup_line_label ( gc, desc_to_gpio ( desc ) - gpio_device_get_base ( gdev ) );
	if (IS_ERR_OR_NULL ( owner ))
		return false;
	ours = (strcmp ( owner, label ) == 0);
	kfree ( owner );
	return ours;
}

enum optic_errorcode optic_gpio_init ( const uint8_t pin, const uint8_t as_output,
				       uint8_t *p_irq, const char *label )
{
	int irq;

	if (gpio_request ( pin, label ) < 0) {
		/* only clean up if the pin is actually asserted. */
		if ((gpio_get_value ( pin ) != 0) && optic_gpio_held_as ( pin, label )) {
			gpio_free ( pin );
			OPTIC_DEBUG_ERR("gpio port %d made free", pin);
		}
		/* ONE retry, then give up. */
		if (gpio_request ( pin, label ) < 0)
			return OPTIC_STATUS_GPIO_REQUEST_FAIL;
	}

	if (as_output != 0) {
		if (gpio_direction_output ( pin, 1 ) != 0) {
			gpio_free ( pin );	/* a failed claim keeps nothing */
			return OPTIC_STATUS_GPIO_DIRECTION_FAIL;
		}
	} else if (p_irq != NULL) {
		/* an interrupt line must be an input: gpiolib refuses an interrupt on a line that is an output (one left so
		 * by an earlier user in the same boot), and the TX_DISABLE request would then fail */
		(void) gpio_direction_input ( pin );
	}

	if (p_irq == NULL)
		return OPTIC_STATUS_OK;

	/* the number is stored in one byte, where 0xFF means "no interrupt": only 1..254 is usable, and any other answer
	 * is a failed claim, which keeps nothing and leaves the caller's byte as it was */
	irq = gpio_to_irq ( pin );
	if ((irq <= 0) || (irq >= 0xFF)) {
		gpio_free ( pin );
		return OPTIC_STATUS_GPIO_IRQ_FAIL;
	}
	*p_irq = (uint8_t) irq;

	return OPTIC_STATUS_OK;
}

void optic_gpio_free ( const uint8_t pin )
{
	gpio_free ( pin );
}

enum optic_errorcode optic_gpio_set_input ( const uint8_t pin, const char *label )
{
	if (gpio_request ( pin, label ) < 0)
		return OPTIC_STATUS_GPIO_REQUEST_FAIL;

	(void) gpio_direction_input ( pin );

	return OPTIC_STATUS_OK;
}

int optic_gpio_get ( const uint8_t pin )
{
	return (gpio_get_value ( pin ) != 0) ? 1 : 0;
}

void optic_ll_gpio_sd_claimed ( const uint8_t signal_detect_port )
{
	optic_sd_gpio_claimed = signal_detect_port;
}

enum optic_errorcode optic_ll_gpio_exit ( const uint8_t signal_detect_port )
{
#if (OPTIC_GPIO == ACTIVE)
	if (optic_sd_gpio_claimed == (int) signal_detect_port) {
		gpio_free ( signal_detect_port );
		optic_sd_gpio_claimed = -1;
	}
#else
	(void)signal_detect_port;
#endif

	return OPTIC_STATUS_OK;
}



/*! @} */
/*! @} */
