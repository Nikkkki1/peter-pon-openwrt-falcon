/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#ifndef _drv_onu_ssb_h
#define _drv_onu_ssb_h

/** \addtogroup ONU_LL_REFERENCE GPON Low-level Functions
   @{
*/

/** \addtogroup ONU_LL_SSB Shared Segment Buffer Low-level Functions

   Low-level functions to control the Shared Segment Buffer (SSB).
   @{
*/

/** Aging command max size [bytes]*/
#define SSB_CMD_AGING_SIZE	48

#define SBB_SEG_GET(len_bytes)	\
	((len_bytes) ? ((len_bytes)-1)/ONU_GPE_BUFFER_SEGMENT_SIZE + 1 : 0)

typedef int (*ssb_write_t) (const uint32_t qid, const uint32_t gem_port_index,
			    const uint32_t pdu_type,
			    const uint32_t plen, const uint8_t *data,
			    const uint32_t *hdr, const uint32_t tag);

/**
   Initialize the SSB block (ssb0).
*/
void ssb_init(void);

int ssb_data_write(const uint32_t max_len, const uint8_t *data,
		   uint32_t *hlsa, uint32_t *tlsa,
		   const uint32_t *hdr, const uint32_t tag);

int ssb_egress_info_read(const uint8_t epn, struct onu_pdu_info *info);

/**
   Convert the link data buffer

   \param data       Link data buffer
   \param info       PDU information retrieved from queue

*/
void link_info_read(const uint32_t *data, struct onu_pdu_info *info);

/**
   Execute a read request.

   \param idx        Link Interface Index

*/
void link_data_request(const uint8_t idx);

/**
   Read Link FIFO data.

   \param idx        Link Interface Index
   \param pos        Data buffer position
   \param max_size   Data buffer size (in 32 bit words)
   \param data       Data buffer

*/
int link_fifo_read(const uint8_t idx, uint32_t *pos, const uint32_t max_size, uint32_t *data);

/**
   Read the PDU data from the hardware.
   In case that the data pointer is zero the PDU will be freed.

   \param info       PDU information to be used
   \param data       PDU data retrieved from queue
*/
int ssb_ingress_data_read(const struct onu_pdu_info *info, uint8_t *data);

/**
   Read the PDU data from the hardware.
   In case that the data pointer is zero the PDU will be freed.

   \param info       PDU information to be used
   \param data       PDU data retrieved from queue
*/
int ssb_egress_data_read(const struct onu_pdu_info *info, uint8_t *data);

/** Write data to free segments

   \param qid            Queue ID
   \param gem_port_index GEM Port Index
   \param pdu_type       \ref GPE_PDU_TYPE_ETH for downstream or
		         \ref GPE_PDU_TYPE_OMCI for upstream direction
   \param plen            data length
   \param data           OMCI PDU or Ethernet frame (not padded, no fcs)

   \return
   - -2 inserting of segment failed
   - -1 out of memory, can not allocate free segment
   - 0 success
*/
int ssb_iqueue_write(const uint32_t qid, const uint32_t gem_port_index,
		     const uint32_t pdu_type,
		     const uint32_t plen, const uint8_t *data,
		     const uint32_t *hdr, const uint32_t tag);

/** Write SCE command to the ingress queue \ref ONU_GPE_INGRESS_QUEUE_CPU_DS

   \param lsa        LSA
   \param len        command length
   \param cmd        command data

   \return
   - -2 inserting of segment failed
   - -1 out of memory, can not allocate free segment
   - 0 success
*/
int ssb_cmd_write(const uint16_t lsa, const uint32_t len, const uint8_t *cmd);

int ssb_equeue_write(const uint32_t qid, const uint32_t gem_port_index,
		     const uint32_t pdu_type,
		     const uint32_t plen, const uint8_t *data,
		     const uint32_t *hdr, const uint32_t tag);

int ssb_equeue_read(const uint32_t qid, const uint32_t max_len,
		    uint8_t *data, uint32_t *len);

/**
   Read the 9 RAR (address-reduction) registers from the SBS0RED register block.
   \param out array of at least 9 uint32_t
   \return 0 on success
*/
int ssb_rar_get(uint32_t *out);

/**
   Program the 9 RAR registers in the SBS0RED block. Per entry: nonzero installs
   the 17-bit data and sets the valid strobe (bit 17); zero clears the strobe.
   \param in array of at least 9 uint32_t
   \return 0 on success
*/
int ssb_rar_set(const uint32_t *in);

struct ssb_test_record;

/**
   Test `seg_count' (8-bit) free segments with `pattern' (0 = the six-pattern sweep); the last
   `ring' results land in masks[]/addrs[]. Sleeps ~525 ms per segment, holds no lock.
   \return failed-segment count, or -1 when the free pool is empty
*/
int ssb_segm_test_range(uint32_t seg_count, const uint32_t pattern, uint32_t *masks,
			uint32_t *addrs, const uint32_t ring);

/** Print the 19 ERR-level lines describing one failed segment. */
void ssb_segm_tst_rslt_print(const struct ssb_test_record *rec);

/** One RAR word per nonzero nibble of the failed-word bitmap; `count' receives how many (<= 4). */
void get_slices_addresses(const struct ssb_test_record *rec, uint32_t *out, uint8_t *count);

#if defined(INCLUDE_DUMP)

/**
   Dump the SSB memory.
*/
void ssb_dump(struct seq_file *s);

void ssb_statistics_dump(struct seq_file *s);
void ssb_checked_dump(struct seq_file *s);
void ssb_errors_dump(struct seq_file *s);
void ssb_rar_dump(struct seq_file *s);

#endif

/*! @} */

/*! @} */

#endif
