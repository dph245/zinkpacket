#include <mesh/Dispatcher.h>

// ZEPHCORE: packet logging (MESH_PACKET_LOGGING) lives in the roles' logRx/logTx
// hooks, see helpers/PacketLog.h.

#include <math.h>

// ZEPHCORE: log module backing MESH_DEBUG_PRINTLN (see MeshCore.h); snprintf for
// formatLbtStatus().
#include <stdio.h>
#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(zephcore_dispatcher, CONFIG_ZEPHCORE_LORA_LOG_LEVEL);

#if defined(CONFIG_ZEPHCORE_AX25)
// ZEPHCORE: passive AX.25 diagnostics use the console, including in builds
// without Zephyr logging. The radio adapter already filters LoRa CRC errors.
#include <zephyr/sys/printk.h>
#include <mesh/Ax25Address.h>
#endif

namespace mesh {

#define MIN_TX_BUDGET_AIRTIME_DIV  2      // require at least 1/N of estimated airtime as budget before TX

// ZEPHCORE: no MAX_RX_DELAY_MILLIS (no score-based RX delay: the adaptive
// contention window replaces it), no MIN_TX_BUDGET_RESERVE_MS (the budget gate
// lives in checkSend() only), no NOISE_FLOOR_CALIB_INTERVAL (the radio schedules
// its own sampling, see maintenanceLoop()).

// ZEPHCORE: out-of-line constructor (upstream's is inline in the header).
Dispatcher::Dispatcher(Radio& radio, MillisecondClock& ms, PacketManager& mgr)
  : _radio(&radio), _ms(&ms), _mgr(&mgr)
{
  outbound = NULL;
  outbound_priority = 0;
  total_air_time = rx_air_time = 0;
  next_tx_time = 0;
  cad_busy_start = 0;
  lbt_busy_start = 0;
  lbt_next_warn = 0;
  lbt_streak_max = 0;
  lbt_refusals = 0;
  lbt_forced = 0;
  tx_hold = false;
  wait_rx_end = false;
  rx_end_seq_seen = 0;
  tx_budget_ms = 0;
  tx_budget_frac = 0;
  last_budget_update = 0;
  duty_cycle_window_ms = 0;
  _err_flags = 0;
  radio_nonrx_start = 0;
  prev_isrecv_mode = true;
  cad_offset_shadow = 0;
  cad_offset_shadow_valid = false;
  n_sent_flood = n_sent_direct = 0;
  n_recv_flood = n_recv_direct = 0;
  _tx_queued_cb = NULL;
  _tx_queued_user_data = NULL;
  _wake_cb = NULL;
  _wake_user_data = NULL;
}

void Dispatcher::begin() {
  n_sent_flood = n_sent_direct = 0;
  n_recv_flood = n_recv_direct = 0;
  _err_flags = 0;
  uint32_t now = (uint32_t)_ms->getMillis();
  radio_nonrx_start = now;

  duty_cycle_window_ms = getDutyCycleWindowMs();
  tx_budget_ms = getMaxTxBudgetMs();
  tx_budget_frac = 0;
  last_budget_update = now;
  next_tx_time = now;

  _radio->begin();
  prev_isrecv_mode = _radio->isInRecvMode();
}

// ZEPHCORE: duty cycle as a percentage (upstream: getAirtimeBudgetFactor()).
uint8_t Dispatcher::getDutyCyclePercent() const {
  return 10;   // EU 868 default
}

// ZEPHCORE: the regional cap can only tighten the existing airtime setting.
uint16_t Dispatcher::effectiveDutyPermille() const {
  const uint16_t normal = getDutyCyclePercent() * 10U;
  const auto band = getTxBand();
  return band.valid() && (normal == 0 || band.duty_permille < normal) ? band.duty_permille : normal;
}

uint32_t Dispatcher::getMaxTxBudgetMs() const {
  return uint64_t(duty_cycle_window_ms) * effectiveDutyPermille() / 1000U;
}

void Dispatcher::updateTxBudget() {
  const uint16_t duty = effectiveDutyPermille();
  if (duty == 0 || duty_cycle_window_ms == 0) return;

  const uint32_t now = (uint32_t)_ms->getMillis();
  const uint32_t elapsed = now - last_budget_update;
  last_budget_update = now;
  const uint32_t max_budget = getMaxTxBudgetMs();

  // Thousandths of a ms: the division's remainder carries to the next call.
  const uint64_t credit = (uint64_t)elapsed * duty + tx_budget_frac;
  const uint64_t budget = tx_budget_ms + credit / 1000U;
  if (budget >= max_budget) {
    tx_budget_ms = max_budget;
    tx_budget_frac = 0;
  } else {
    tx_budget_ms = (uint32_t)budget;
    tx_budget_frac = (uint16_t)(credit % 1000U);
  }
}

// ZEPHCORE: use the same occupied-channel and airtime checks for each protocol.
bool Dispatcher::txFrameAllowed(uint32_t airtime) const {
  const auto band = getTxBand();
  return airtime && (!band.enabled() ||
      (band.contains(_radio->getActiveFrequencyHz(), _radio->getActiveBandwidthHz()) &&
       airtime < getMaxTxBudgetMs()));
}

void Dispatcher::waitForTxBudget(uint32_t needed_ms) {
  const uint32_t duty = effectiveDutyPermille();
  const uint64_t delay = (uint64_t(needed_ms) * 1000U + duty - 1U) / duty;
  const uint32_t wait = delay < INT32_MAX ? uint32_t(delay) + 1U : INT32_MAX;
#if defined(CONFIG_ZEPHCORE_AX25_LINK)
  tx_budget_resume = futureMillis(wait);
  tx_budget_hold = true;
#endif
  notifyTxQueued(wait);
}

#if defined(CONFIG_ZEPHCORE_AX25_LINK)
bool Dispatcher::txAirtimeHeld() const {
  const uint32_t now = _ms->getMillis();
  return (regional_tx_hold && (int32_t)(regional_tx_resume - now) > 0) ||
      (tx_budget_hold && (int32_t)(tx_budget_resume - now) > 0);
}
#endif

// ZEPHCORE: no calcRxDelay() (see top of file).

uint32_t Dispatcher::getCADFailRetryDelay() const {
  return 200;
}
uint32_t Dispatcher::getCADFailMaxDuration() const {
  return 4000;   // 4 seconds
}

// ZEPHCORE: LBT starvation window (see onLbtRefused()) and the admin exemption
// from the duty-cycle gate (see txBudgetShortfall()).
uint32_t Dispatcher::getTxStarvationDuration() const {
  return 60000;
}

// ZEPHCORE: a backstop for a wedged radio, never tripped by traffic: every
// ended reception restarts the count, and the bound outlasts three
// maximum-length packets on slow presets (LLD 02 §19).
uint32_t Dispatcher::getRxStuckDuration() const {
  uint32_t three_max = 3 * _radio->getEstAirtimeFor(MAX_TRANS_UNIT);
  return three_max > 10000 ? three_max : 10000;
}

bool Dispatcher::isAdminPacket(const Packet* pkt) {
  if (pkt->isAx25Tx()) return false;  // ZEPHCORE: AX.25 never uses the admin exemption
  uint8_t t = pkt->getPayloadType();
  return t == PAYLOAD_TYPE_REQ || t == PAYLOAD_TYPE_RESPONSE ||
         t == PAYLOAD_TYPE_ANON_REQ || t == PAYLOAD_TYPE_CONTROL;
}

#if defined(CONFIG_ZEPHCORE_AX25)
// ZEPHCORE: use the same extended fallback for received and queued frames.
static bool decodeAx25Fallback(ax25_result result, const uint8_t* raw, size_t length, ax25_frame& frame) {
  return (result == AX25_UNEXPECTED_INFORMATION || result == AX25_TRUNCATED) &&
      ax25_decode_extended(raw, length, &frame) == AX25_OK;
}
#endif

void Dispatcher::loop() {
  // ZEPHCORE: noise-floor sampling, the radio stall watchdog and AGC hygiene run
  // from maintenanceLoop() on their own deadlines, not on every loop() pass.

  if (outbound) {  // waiting for outbound send to be completed
    // ZEPHCORE: read isTxActive() BEFORE isSendComplete(): the radio publishes
    // completion before it drops isTxActive(), so "not active" here guarantees a
    // finished transmit is already latched and collected below.
    bool tx_active = _radio->isTxActive();
    if (_radio->isSendComplete()) {
      accountTx();  // ZEPHCORE: the same accounting for both protocols
      _radio->onSendFinished();
      // ZEPHCORE: AX.25 has its own counters and completion callback.
#if defined(CONFIG_ZEPHCORE_AX25)
      if (outbound->isAx25Tx()) {
        n_sent_ax25++;
#if defined(CONFIG_ZEPHCORE_WA8DED)
        // ZEPHCORE: report the actual transmitted bytes, including any VIA H bit.
        if (ax25_monitor) {
          ax25_frame frame;
          const uint8_t* raw = outbound->payload;
          const size_t length = outbound->payload_len;
          const auto result = ax25_decode(raw, length, &frame);
          if (result == AX25_OK || decodeAx25Fallback(result, raw, length, frame)) ax25_monitor(frame, true);
        }
#endif
        finishAx25LinkTx(outbound, true);  // ZEPHCORE: only a consumed TX_DONE starts T1
      } else
#endif
      {
        logTx(outbound, 2 + outbound->getPathByteLen() + outbound->payload_len);
        if (outbound->isRouteFlood()) {
          n_sent_flood++;
        } else {
          n_sent_direct++;
        }
      }
      releasePacket(outbound);  // return to pool
      outbound = NULL;
    } else if (!tx_active && millisHasNowPassed(outbound_expiry)) {  // ZEPHCORE: only once the radio has concluded
      MESH_DEBUG_PRINTLN("%s Dispatcher::loop(): WARNING: outbound packed send timed out!", getLogDateTime());

      _radio->onSendFinished();
      // ZEPHCORE: a start accepted for this band may have gone on air even
      // when TX_DONE was lost. Keep the reservation and the pacing interval.
      if (outbound_duty_permille) accountTx();
#if defined(CONFIG_ZEPHCORE_AX25)
      if (outbound->isAx25Tx()) {
        finishAx25LinkTx(outbound, false);  // ZEPHCORE: no successful TX verdict
      } else
#endif
      {
        logTxFail(outbound, 2 + outbound->getPathByteLen() + outbound->payload_len);
      }

      releasePacket(outbound);  // return to pool
      outbound = NULL;
    } else {
      return;  // can't do any more radio activity until send is complete or timed out
    }
  }

  // ZEPHCORE: no inbound (delayed) queue.
  checkRecv();
  checkSend();
}

// ZEPHCORE: use the modem estimate recorded at the accepted start, even if
// the radio was reconfigured before completion.
void Dispatcher::accountTx() {
  total_air_time += outbound_airtime;
  updateTxBudget();
  tx_budget_ms -= outbound_airtime < tx_budget_ms ? outbound_airtime : tx_budget_ms;
  if (outbound_duty_permille && outbound_duty_permille < 1000) {
    // The existing modem estimate truncates fractional milliseconds.
    const uint64_t silence = (uint64_t(outbound_airtime + 1) * (1000U - outbound_duty_permille)
                             + outbound_duty_permille - 1U) / outbound_duty_permille;
    regional_tx_resume = futureMillis(silence <= INT32_MAX ? (uint32_t)silence : INT32_MAX);
    regional_tx_hold = true;
  }
}

// ZEPHCORE: deadline-driven maintenance. The event loop calls
// msUntilNextMaintenance() after every pass and sleeps until the soonest deadline.
void Dispatcher::maintenanceLoop() {
  _radio->triggerNoiseFloorCalibrate(getInterferenceThreshold());

  // Radio stall watchdog (diagnostic only: raises ERR_EVENT_STARTRX_TIMEOUT,
  // surfaced in stats, telemetry, MQTT and the companion status frame). TX
  // counts as active; isTxActive(), never the consuming isSendComplete().
  bool is_active = _radio->isInRecvMode() || _radio->isTxActive();
  if (is_active != prev_isrecv_mode) {
    prev_isrecv_mode = is_active;
    if (!is_active) {
      radio_nonrx_start = (uint32_t)_ms->getMillis();
    }
  }
  if (!is_active && (uint32_t)_ms->getMillis() - radio_nonrx_start > RADIO_STALL_THRESHOLD_MS) {
    _err_flags |= ERR_EVENT_STARTRX_TIMEOUT;
  }

  _radio->cadMaintenance();    // adaptive CAD probing + staircase
  _radio->radioMaintenance();  // AGC unstick + temperature-drift recal (sleeps the chip)

  // Surface CAD offset changes so the role persists them.
  int8_t cad_off = _radio->getCadOffset();
  if (!cad_offset_shadow_valid) {
    cad_offset_shadow = cad_off;
    cad_offset_shadow_valid = true;
  } else if (cad_off != cad_offset_shadow) {
    cad_offset_shadow = cad_off;
    onCadOffsetChanged(cad_off);
  }
}

uint32_t Dispatcher::msUntilNextMaintenance() {
  uint32_t now = (uint32_t)_ms->getMillis();
  uint32_t next = _radio->msUntilNextMaintenance();

  // The stall verdict is a latched bit; once raised its deadline is permanently
  // in the past, so stop reporting it or the loop would spin at its minimum.
  if (!prev_isrecv_mode && !(_err_flags & ERR_EVENT_STARTRX_TIMEOUT)) {
    next = maintenanceSooner(next, maintenanceUntil(now, radio_nonrx_start + RADIO_STALL_THRESHOLD_MS));
  }
  return next;
}

bool Dispatcher::tryParsePacket(Packet* pkt, const uint8_t* raw, int len) {
  if (len < 2 || len > MAX_TRANS_UNIT) return false;  // ZEPHCORE: bound the extent before reading
  int i = 0;

  pkt->header = raw[i++];
  if (pkt->getPayloadVer() > PAYLOAD_VER_1) {
    MESH_DEBUG_PRINTLN("%s Dispatcher::checkRecv(): unsupported packet version", getLogDateTime());
    return false;
  }

  if (pkt->hasTransportCodes()) {
    if (len < 6) return false;  // ZEPHCORE: header + two codes + path length
    memcpy(&pkt->transport_codes[0], &raw[i], 2); i += 2;
    memcpy(&pkt->transport_codes[1], &raw[i], 2); i += 2;
  } else {
    pkt->transport_codes[0] = pkt->transport_codes[1] = 0;
  }

  pkt->path_len = raw[i++];
  uint8_t path_mode = pkt->path_len >> 6;  // upper 2 bits (legacy firmware: 00)
  if (path_mode == 3) {   // Reserved for future
    MESH_DEBUG_PRINTLN("%s Dispatcher::checkRecv(): unsupported path mode: 3", getLogDateTime());
    return false;
  }

  uint8_t path_byte_len = (pkt->path_len & 63) * pkt->getPathHashSize();
  if (path_byte_len > MAX_PATH_SIZE || i + path_byte_len > len) {
    MESH_DEBUG_PRINTLN("%s Dispatcher::checkRecv(): partial or corrupt packet received, len=%d", getLogDateTime(), len);
    return false;
  }

  memcpy(pkt->path, &raw[i], path_byte_len); i += path_byte_len;

  pkt->payload_len = len - i;  // payload is remainder
  if (pkt->payload_len > sizeof(pkt->payload)) {
    MESH_DEBUG_PRINTLN("%s Dispatcher::checkRecv(): packet payload too big, payload_len=%d", getLogDateTime(), (uint32_t)pkt->payload_len);
    return false;
  }

  memcpy(pkt->payload, &raw[i], pkt->payload_len);

  return true;  // success
}

#if defined(CONFIG_ZEPHCORE_AX25)
// ZEPHCORE: only the first unmarked VIA address can authorize a repeat.
void Dispatcher::digipeatAx25(const uint8_t* raw, size_t length, const ax25_frame& frame) {
  if (frame.address_count <= 2) return;
  const char* call = getAx25DigiCall();
  ax25_address local{};
  if (!parse_ax25_address(call, call + strlen(call), local)) return;

  for (unsigned i = 2; i < frame.address_count; ++i) {
    const auto& via = frame.addresses[i];
    if (via.address_flag) continue;
    if (via.ssid == local.ssid && via.callsign_length == local.callsign_length &&
        memcmp(via.callsign, local.callsign, local.callsign_length) == 0) {
      queueValidAx25Frame(raw, length, nullptr, 0, i);
    }
    return;
  }
}

// ZEPHCORE: consume AX.25 frames before they reach the MeshCore packet pool.
bool Dispatcher::handleAx25Rx(const uint8_t* raw, int len) {
  ax25_frame frame;
  const ax25_result result = ax25_decode(raw, len, &frame);
  const bool extended = decodeAx25Fallback(result, raw, len, frame);
  if (result == AX25_OK || extended) {
#if defined(CONFIG_ZEPHCORE_WA8DED)
    if (ax25_monitor) ax25_monitor(frame, false);  // ZEPHCORE: independent of AX.25 ownership
#endif
    const bool segmented = ax25_digi_rx && ax25_digi_rx(frame, extended);
    if (ax25_link_rx) {
      if (!extended && !segmented) ax25_link_rx(frame);
    } else if (ax25_rx_callback) ax25_rx_callback(raw, len - 2);
    if (!segmented) digipeatAx25(raw, len, frame);
    const ax25_address& destination = frame.addresses[0];
    const ax25_address& source = frame.addresses[1];
    printk("AX25 RX src=%.*s-%u dst=%.*s-%u via=%u len=%d info_len=%u rssi_dbm=%d snr_q4=%d fcs=ok crc=%02x%02x\n",
           (int)source.callsign_length, source.callsign, (unsigned)source.ssid,
           (int)destination.callsign_length, destination.callsign, (unsigned)destination.ssid,
           (unsigned)(frame.address_count - 2), len, (unsigned)frame.information_length,
           (int)_radio->getLastRSSI(), (int)(_radio->getLastSNR() * 4.0f),
           (unsigned)raw[len - 1], (unsigned)raw[len - 2]);
    return true;
  }
  if (result == AX25_BAD_FCS && ax25_has_valid_addresses(raw, len)) {
    printk("AX25 DROP fcs=bad len=%d crc=%02x%02x\n",
           len, (unsigned)raw[len - 1], (unsigned)raw[len - 2]);
    return true;
  }
  return false;
}
#endif

void Dispatcher::checkRecv() {
  // ZEPHCORE: drain the whole RX ring per call. The mesh thread wakes on a
  // k_event bit, and several arrivals coalesce into one wake.
  for (;;) {
    Packet* pkt;
    float score;
    uint32_t air_time;
    {
      uint8_t raw[MAX_TRANS_UNIT+1];
      int len = _radio->recvRaw(raw, MAX_TRANS_UNIT);
      if (len <= 0) {
        break;  // ring empty
      }
#if defined(CONFIG_ZEPHCORE_AX25)
      // ZEPHCORE: a shifted AX.25 callsign starts at 0x60 ('0') or higher.
      // Its first byte cannot be a supported MeshCore version-0 header.
      if ((raw[0] >> PH_VER_SHIFT) > PAYLOAD_VER_1 && handleAx25Rx(raw, len)) {
        continue;
      }
#endif
      logRxRaw(_radio->getLastSNR(), _radio->getLastRSSI(), raw, len);

      pkt = _mgr->allocNew();
      if (pkt == NULL) {
        MESH_DEBUG_PRINTLN("%s Dispatcher::checkRecv(): WARNING: received data, no unused packets available!", getLogDateTime());
        break;
      }
      if (tryParsePacket(pkt, raw, len)) {
        pkt->_snr = (int8_t)(_radio->getLastSNR() * 4.0f);
        score = _radio->packetScore(_radio->getLastSNR(), len);
        air_time = _radio->getEstAirtimeFor(len);
        rx_air_time += air_time;
      } else {
        _mgr->free(pkt);  // put back into pool
        continue;
      }
    }
    logRx(pkt, pkt->getRawLength(), score);   // hook for custom logging

    if (pkt->isRouteFlood()) {
      n_recv_flood++;
    } else {
      n_recv_direct++;
    }
    processRecvPacket(pkt);  // ZEPHCORE: always immediately (no score-based RX delay)
  }
}

void Dispatcher::processRecvPacket(Packet* pkt) {
  DispatcherAction action = onRecvPacket(pkt);
  if (action == ACTION_RELEASE) {
    _mgr->free(pkt);
  } else if (action == ACTION_MANUAL_HOLD) {
    // sub-class is wanting to manually hold Packet instance, and call releasePacket() at appropriate time
  } else {   // ACTION_RETRANSMIT*
    uint8_t priority = (action >> 24) - 1;
    uint32_t _delay = action & 0xFFFFFF;

    queueRetransmit(pkt, priority, _delay);  // ZEPHCORE: overridable (forwarder role)
  }
}

// ZEPHCORE: upstream's inline queueOutbound() from processRecvPacket().
void Dispatcher::queueRetransmit(Packet* pkt, uint8_t priority, uint32_t delay_millis) {
  stampQueued(pkt, delay_millis);  // ZEPHCORE: LBT logging, per-hop delay
  _mgr->queueOutbound(pkt, priority, futureMillis(delay_millis));
  if (delay_millis > 0) notifyTxQueued(delay_millis);  // ZEPHCORE: wake for the deferred TX
}

// ZEPHCORE: legacy duty-cycle gate requires half an MTU's worth of credit.
uint32_t Dispatcher::txBudgetShortfall() const {
  if (getDutyCyclePercent() == 0) return 0;
  const uint32_t threshold = _radio->getEstAirtimeFor(MAX_TRANS_UNIT) / MIN_TX_BUDGET_AIRTIME_DIV;
  return threshold > tx_budget_ms ? threshold - tx_budget_ms : 0;
}

// ZEPHCORE: the driver's LBT refused the transmit (a TRUE reading of a busy
// channel: re-queue, never force). Warn every getCADFailMaxDuration(); after
// getTxStarvationDuration() of nothing but refusals the detector is judged too
// sensitive and relaxed one step, regardless of cad.auto (persisted via
// onCadOffsetChanged()). Any successful transmit ends the streak.
void Dispatcher::onLbtRefused(uint32_t now, int len, uint32_t rx_seq) {
  uint32_t retry = getCADFailRetryDelay();
  LOG_INF("checkSend: startSendRaw refused (LBT busy), re-queuing delay=%u", retry);
  noteTxAttempt(outbound, NULL, retry);  // before the count moves: ref = refusals before this one
  if (lbt_refusals < 255) lbt_refusals++;  // ref= on the LBT lines
  if (outbound->_zc_lbt_since == 0) outbound->_zc_lbt_since = now ? now : 1;  // cad.ceiling counts from here
  holdTxUntil(now + retry);  // nothing else goes out before the retry either
  waitForRxEnd(rx_seq);        // a busy CAD is usually a packet we are about to receive

  if (lbt_busy_start == 0) {
    lbt_busy_start = now;
    lbt_next_warn = now + getCADFailMaxDuration();
  } else {
    uint32_t streak = now - lbt_busy_start;
    if (streak > lbt_streak_max) lbt_streak_max = streak;

    if ((int32_t)(now - lbt_next_warn) >= 0) {
      _err_flags |= ERR_EVENT_CAD_TIMEOUT;
      LOG_WRN("checkSend: LBT has refused TX for %ums (len=%d, noise=%d) — channel busy or CAD too sensitive",
              (unsigned)streak, len, _radio->getNoiseFloor());
      lbt_next_warn = now + getCADFailMaxDuration();
    }
    if (streak > getTxStarvationDuration()) {
      if (_radio->cadRelaxOnTxStarvation()) {
        LOG_ERR("checkSend: TX starved %ums — relaxed CAD one step", (unsigned)streak);
        noteTxAttempt(outbound, "relax", 0);
      } else {
        LOG_ERR("checkSend: TX starved %ums — CAD already at its least sensitive step, channel may be genuinely busy",
                (unsigned)streak);
        noteTxAttempt(outbound, "relax-max", 0);
      }
      lbt_busy_start = now;
      lbt_next_warn = now + getCADFailMaxDuration();
    }
  }
  if (!outbound->isAx25Tx()) logTxFail(outbound, outbound->getRawLength());
  // Due now: next_tx_time holds it, and checkSend() must keep seeing a due
  // packet to notice the reception end that reschedules the retry. Front of the
  // queue: it keeps its place ahead of equal-priority packets.
  _mgr->requeueOutbound(outbound, outbound_priority, futureMillis(0));
  outbound = NULL;
  notifyTxQueued(retry);
}

// ZEPHCORE: `get lbt.stats`. Streaks are LBT refusals with no transmit between
// them; the radio appends its per-attempt outcome counters.
int Dispatcher::formatLbtStatus(char* buf, int cap) {
  if (cap <= 0) return 0;
  uint32_t now = (uint32_t)_ms->getMillis();
  uint32_t streak = lbt_busy_start ? now - lbt_busy_start : 0;
  int n = snprintf(buf, cap, "streak:%ums max:%ums ref:%u ceil:%u",
                   (unsigned)streak, (unsigned)(streak > lbt_streak_max ? streak : lbt_streak_max),
                   (unsigned)lbt_refusals, (unsigned)lbt_forced);
  if (n < 0) return 0;
  if (n < cap) n += _radio->formatLbtCounters(buf + n, cap - n);
  return n < cap ? n : cap - 1;  // snprintf reports the untruncated length
}

void Dispatcher::resetLbtStats() {
  lbt_streak_max = 0;
  lbt_forced = 0;
  _radio->resetLbtCounters();
}

// ZEPHCORE: first-queue stamp for the LBT lines' q=/d= (Packet::_zc_queued_ms),
// and the cad.ceiling clock cleared (Packet::_zc_lbt_since). Only the two
// first-queue sites call it; LBT and budget re-queues keep both.
// ZEPHCORE: see Dispatcher.h.
uint32_t Dispatcher::msSinceRxEnd(uint32_t now) const {
  uint32_t end = _radio->getLastRxEndMillis();
  uint32_t lag = now - end;
  return (end == 0 || lag > 2000) ? 0 : lag;
}

void Dispatcher::stampQueued(Packet* pkt, uint32_t delay_ms) {
  pkt->_zc_lbt_since = 0;
#ifdef CONFIG_ZEPHCORE_LBT_LOGGING
  pkt->_zc_queued_ms = (uint32_t)_ms->getMillis();
  pkt->_zc_queue_delay_ms = delay_ms;
#else
  (void)pkt; (void)delay_ms;
#endif
}

// ZEPHCORE: LBT diagnostic line; NULL outcome = the radio's account of its last
// startSendRaw(). Nothing at all unless CONFIG_ZEPHCORE_LBT_LOGGING.
void Dispatcher::noteTxAttempt(const Packet* pkt, const char* outcome, uint32_t retry_ms) {
#ifdef CONFIG_ZEPHCORE_LBT_LOGGING
  if (pkt && pkt->isAx25Tx()) return;  // LBT packet log describes MeshCore headers.
  char buf[96];
  if (outcome == NULL) {
    if (_radio->formatLastTxAttempt(buf, sizeof(buf)) <= 0) {
      buf[0] = '?';
      buf[1] = 0;
    }
    outcome = buf;
  }
  logTxAttempt(pkt, outcome, retry_ms);
#else
  (void)pkt; (void)outcome; (void)retry_ms;
#endif
}

void Dispatcher::checkSend() {
  uint32_t now = (uint32_t)_ms->getMillis();
#if defined(CONFIG_ZEPHCORE_AX25_LINK)
  tx_budget_hold = false;
#endif
  // ZEPHCORE: a hold ends when its time is reached, on any pass, so the stamp
  // never ages into the wrong half of the 32-bit clock (LLD 02 §22).
  if (tx_hold && (int32_t)(next_tx_time - now) <= 0) tx_hold = false;
  if (regional_tx_hold && (int32_t)(regional_tx_resume - now) <= 0) regional_tx_hold = false;

  if (_mgr->getOutboundCount(now) == 0) {
    cad_busy_start = 0;
    // ZEPHCORE: only a genuinely EMPTY queue ends an LBT streak — a refusal
    // re-queues a backoff ahead, so "nothing due now" is not "nothing pending".
    if (_mgr->getOutboundTotal() == 0) {
      lbt_busy_start = 0;
      lbt_refusals = 0;
      wait_rx_end = false;
    }
    return;
  }

  // ZEPHCORE: keep the radio's pacing interval across configuration changes.
  const bool restricted = getTxBand().enabled();
  if (regional_tx_hold) {
    notifyTxQueued(regional_tx_resume - now);
    return;
  }

  updateTxBudget();

  // ZEPHCORE: when credit is low, choose an eligible admin packet explicitly.
  int admin = -1;
  uint8_t admin_priority = 0xff;
  const uint32_t shortfall = restricted ? 0 : txBudgetShortfall();
  if (shortfall) {
    for (int i = 0; i < _mgr->getOutboundTotal(); ++i) {
      if ((int32_t)(_mgr->getOutboundSchedule(i) - now) > 0) continue;
      const uint8_t priority = _mgr->getOutboundPriority(i);
      if (priority < admin_priority && isAdminPacket(_mgr->getOutboundByIdx(i))) {
        admin = i;
        admin_priority = priority;
      }
    }
    if (admin < 0) {
      waitForTxBudget(shortfall);
      return;
    }
  }

  // ZEPHCORE: a deferral waits for the reception it deferred to, then retries a
  // random number of LBT slots after its end, not on a timer drawn before it
  // (devdocs/lld/02-core-mesh.md §19). A completed reception also proves the
  // radio is not stuck, so the 4 s recovery count starts over.
  uint32_t rx_seq = _radio->getRxEndSeq();
  if (wait_rx_end && rx_seq != rx_end_seq_seen) {
    wait_rx_end = false;
    cad_busy_start = 0;
    uint32_t retry = getCADFailRetryDelay();
    // From the reception's actual end: the mesh thread may have spent tens of
    // ms processing that packet first. A stale or missing stamp means now.
    uint32_t lag = msSinceRxEnd(now);
    holdTxUntil(now - lag + retry);
#ifdef CONFIG_ZEPHCORE_LBT_LOGGING
    char what[24];
    snprintf(what, sizeof(what), "rx-end lag=%u", (unsigned)lag);
    noteTxAttempt(NULL, what, retry);
#else
    noteTxAttempt(NULL, "rx-end", retry);
#endif
  }

  // ZEPHCORE: a busy deferral holds every transmit until next_tx_time, even once
  // the channel clears (as upstream): otherwise every node that waited out the
  // same packet sends at the instant it ends. Reached exactly = may send.
  if (tx_hold && (int32_t)(next_tx_time - now) > 0) {
    notifyTxQueued(next_tx_time - now + 1);
    return;
  }
  tx_hold = false;

  // ZEPHCORE: another radio on this node is mid-reception (forwarder role).
  if (holdTxForOtherRadio(now)) {
    uint32_t retry = getCADFailRetryDelay();
    holdTxUntil(futureMillis(retry));
    noteTxAttempt(NULL, "hold-peer", retry);
    notifyTxQueued(retry + 1);
    return;
  }

  // ZEPHCORE: also defer while the radio is not command-ready.
  bool is_receiving = _radio->isReceiving();
  bool is_radio_ready = _radio->isRadioReady();
  if (is_receiving || !is_radio_ready) {
    if (cad_busy_start == 0) {
      cad_busy_start = now;   // record when CAD busy state started
    }

    if (now - cad_busy_start > getRxStuckDuration()) {  // ZEPHCORE: upstream getCADFailMaxDuration()
      _err_flags |= ERR_EVENT_CAD_TIMEOUT;

      LOG_ERR("checkSend: CAD timeout exceeded (isReceiving=%d, isRadioReady=%d, inRecvMode=%d, rssi=%.1f, snr=%.1f, noise=%d, rx_ok=%u, rx_err=%u)",
              (int)is_receiving, (int)is_radio_ready, (int)_radio->isInRecvMode(),
              (double)_radio->getLastRSSI(), (double)_radio->getLastSNR(), _radio->getNoiseFloor(),
              (unsigned)_radio->getPacketsRecv(), (unsigned)_radio->getPacketsRecvErrors());
      // channel activity has gone on too long... (Radio might be in a bad state)
      // force the pending transmit below...
      _radio->recoverRxState();  // ZEPHCORE: walk the chip REST -> fresh RX first
      noteTxAttempt(NULL, "recover", 0);
    } else {
      uint32_t retry = getCADFailRetryDelay();  // fallback if no reception ends
      holdTxUntil(futureMillis(retry));
      waitForRxEnd(rx_seq);
      noteTxAttempt(NULL, is_receiving ? "hold-rx" : "hold-ready", retry);
      notifyTxQueued(retry + 1);  // ZEPHCORE: schedule the wake
      return;
    }
  }
  cad_busy_start = 0;  // reset busy state

  // ZEPHCORE: keep the chosen packet's priority for any requeue.
  outbound_priority = admin < 0 ? _mgr->peekNextOutboundPriority(now) : admin_priority;
  outbound = admin < 0 ? _mgr->getNextOutbound(now) : _mgr->removeOutboundByIdx(admin);
  if (outbound) {
    int len = 0;
    uint8_t raw[MAX_TRANS_UNIT];

    if (!outbound->isAx25Tx()) {
      raw[len++] = outbound->header;
      if (outbound->hasTransportCodes()) {
        memcpy(&raw[len], &outbound->transport_codes[0], 2); len += 2;
        memcpy(&raw[len], &outbound->transport_codes[1], 2); len += 2;
      }
      raw[len++] = outbound->path_len;
      len += Packet::writePath(&raw[len], outbound->path, outbound->path_len);
    }

    if (len + outbound->payload_len > MAX_TRANS_UNIT) {
      MESH_DEBUG_PRINTLN("%s Dispatcher::checkSend(): FATAL: Invalid packet queued... too long, len=%d", getLogDateTime(), len + outbound->payload_len);
#if defined(CONFIG_ZEPHCORE_AX25)
      finishAx25LinkTx(outbound, false);  // ZEPHCORE
#endif
      _mgr->free(outbound);
      outbound = NULL;
    } else {
      memcpy(&raw[len], outbound->payload, outbound->payload_len); len += outbound->payload_len;
      const uint32_t airtime = _radio->getEstAirtimeFor(len);
      // ZEPHCORE: recheck the active modem at transmit time, including after a retune.
#if defined(CONFIG_ZEPHCORE_AX25)
      const auto* tracked = outbound->isAx25Tx() ? findAx25LinkTx(outbound) : nullptr;
      const uint32_t age = tracked ? now - tracked->enqueued : 0;
      const bool expired = tracked && tracked->lifetime &&
          (age >= tracked->lifetime || airtime >= tracked->lifetime - age);
#else
      constexpr bool expired = false;
#endif
      if (expired || !txFrameAllowed(airtime)) {
        LOG_WRN("TX dropped: expired response or outside configured TX limits");
#if defined(CONFIG_ZEPHCORE_AX25)
        finishAx25LinkTx(outbound, false);
#endif
        _mgr->free(outbound);
        outbound = NULL;
        notifyTxQueued(0);
        return;
      }
      if (restricted && airtime > tx_budget_ms) {
        _mgr->requeueOutbound(outbound, outbound_priority, now);
        outbound = NULL;
        waitForTxBudget(airtime - tx_budget_ms);
        return;
      }

      uint32_t max_airtime = airtime * 3 / 2;
      if (max_airtime < 300) max_airtime = 300;  // ZEPHCORE: IRQ/work-queue latency must not clip short packets
      outbound_start = now;

      // ZEPHCORE: final gate, closing the gap since the checks above. Also
      // covers a radio that published its completion but is still re-arming RX.
      if (_radio->isReceiving() || !_radio->isRadioReady() || _radio->isTxActive()) {
        uint32_t retry = getCADFailRetryDelay();
        noteTxAttempt(outbound, "final", retry);
        if (outbound->_zc_lbt_since == 0) outbound->_zc_lbt_since = now ? now : 1;
        _mgr->requeueOutbound(outbound, outbound_priority, futureMillis(0));  // held by next_tx_time
        outbound = NULL;
        holdTxUntil(now + retry);
        waitForRxEnd(rx_seq);
        notifyTxQueued(retry);
        return;
      }

      // ZEPHCORE: cad.ceiling. Deferred that long since its first refusal: send
      // without LBT CAD; a reception in progress still holds it (LLD 02 §27).
      uint32_t ceiling = getLbtCeilingMs();
      bool forced = !restricted && ceiling != 0 && outbound->_zc_lbt_since != 0 &&
                    now - outbound->_zc_lbt_since >= ceiling;
      bool success = forced ? _radio->startSendRawNoLbt(raw, len) : _radio->startSendRaw(raw, len);
      if (!success) {
        onLbtRefused(now, len, rx_seq);  // ZEPHCORE: re-queue (upstream drops the packet)
        return;
      }
      outbound_airtime = airtime;
      outbound_duty_permille = restricted ? effectiveDutyPermille() : 0;
      noteTxAttempt(outbound, forced ? "ceiling" : NULL, 0);
      outbound_expiry = futureMillis(max_airtime);
      cad_busy_start = 0;  // ZEPHCORE: a transmit got out
      wait_rx_end = false;
      if (forced) {
        // Not a clear channel: the LBT streak (and its starvation relax) goes on.
        if (lbt_forced < UINT32_MAX) lbt_forced++;
        LOG_WRN("checkSend: cad.ceiling — sent without LBT after %ums deferred (len=%d)",
                (unsigned)(now - outbound->_zc_lbt_since), len);
      } else {
        if (lbt_busy_start != 0 && now - lbt_busy_start > lbt_streak_max) {
          lbt_streak_max = now - lbt_busy_start;
        }
        lbt_busy_start = 0;
        lbt_refusals = 0;
      }
    }
  }
}

Packet* Dispatcher::obtainNewPacket() {
  auto pkt = _mgr->allocNew();  // TODO: zero out all fields
  if (pkt == NULL) {
    _err_flags |= ERR_EVENT_FULL;
  } else {
    pkt->payload_len = pkt->path_len = 0;
    pkt->_snr = 0;
  }
  return pkt;
}

void Dispatcher::releasePacket(Packet* packet) {
  _mgr->free(packet);
}

void Dispatcher::sendPacket(Packet* packet, uint8_t priority, uint32_t delay_millis) {
  if (!Packet::isValidPathLen(packet->path_len) || packet->payload_len > MAX_PACKET_PAYLOAD) {
    MESH_DEBUG_PRINTLN("%s Dispatcher::sendPacket(): ERROR: invalid packet... path_len=%d, payload_len=%d", getLogDateTime(), (uint32_t) packet->path_len, (uint32_t) packet->payload_len);
    _mgr->free(packet);
  } else {
    stampQueued(packet, delay_millis);  // ZEPHCORE: LBT logging, per-hop delay
    _mgr->queueOutbound(packet, priority, futureMillis(delay_millis));
    // ZEPHCORE: wake the loop even for delay 0. Every sender runs on the mesh
    // thread, but some from an event that does not run loop() (a UI button
    // advert); the drain event is what sends the packet then.
    notifyTxQueued(delay_millis);
  }
}

#if defined(CONFIG_ZEPHCORE_AX25)
// ZEPHCORE: queue the already encoded frame without a MeshCore header.
bool Dispatcher::queueAx25(const uint8_t* frame, size_t length) {
  return !ax25_link_rx && queueAx25Frame(frame, length, nullptr);
}

// ZEPHCORE: requests and responses use the same validated queue as transparent KISS.
bool Dispatcher::queueAx25Link(const uint8_t* frame, size_t length, void (*done)(bool, uint32_t), uint32_t lifetime, uint8_t slot) {
  const bool segmented = slot >= AX25_LINK_CONTEXTS;
  const bool owned = segmented ? ax25_digi_rx != nullptr : ax25_link_rx != nullptr;
  if (!owned || slot >= ax25_tx_contexts || (done && ax25_link_tx[slot].packet)) return false;
  // Leave room for MeshCore and prefer allocating a live segment over a refusal.
  if (segmented && _mgr->getFreeCount() <= (slot == AX25_DIGI_REFUSAL_SLOT ? 5 : 4)) return false;
  return queueAx25Frame(frame, length, done, lifetime, slot);
}

bool Dispatcher::queueAx25Frame(const uint8_t* frame, size_t length, void (*done)(bool, uint32_t), uint32_t lifetime, uint8_t slot) {
  ax25_frame decoded;
  if (length > MAX_PACKET_PAYLOAD) return false;
  const auto result = ax25_decode(frame, length, &decoded);
  if (result != AX25_OK && !decodeAx25Fallback(result, frame, length, decoded)) {
    return false;
  }
  return queueValidAx25Frame(frame, length, done, lifetime, 0, slot);
}

// ZEPHCORE: the original bytes go to the host, only the queued copy changes.
bool Dispatcher::queueValidAx25Frame(const uint8_t* frame, size_t length,
                                     void (*done)(bool, uint32_t), uint32_t lifetime, unsigned via, uint8_t slot) {
  if (length > MAX_PACKET_PAYLOAD) return false;
  const uint32_t airtime = _radio->getEstAirtimeFor(length);
  if (!txFrameAllowed(airtime)) return false;
  Packet* packet = obtainNewPacket();
  if (!packet) return false;
  packet->_zc_ax25_tx = true;
  packet->header = 0;
  packet->payload_len = length;
  memcpy(packet->payload, frame, length);
  if (via) {
    packet->payload[via * (AX25_CALLSIGN_SIZE + 1) + AX25_CALLSIGN_SIZE] |= 0x80;  // VIA H bit
    const uint16_t fcs = ax25_fcs(packet->payload, length - 2);
    packet->payload[length - 2] = uint8_t(fcs);
    packet->payload[length - 1] = uint8_t(fcs >> 8);
  }
  if (done) {
    ax25_link_tx[slot] = {packet, done, (uint32_t)_ms->getMillis(), lifetime};
  }
  sendPacket(packet, slot == AX25_DIGI_REFUSAL_SLOT ? 1 : 0);
  return true;
}

// ZEPHCORE: identify and release the exact tracked transmission.
Dispatcher::Ax25LinkTx* Dispatcher::findAx25LinkTx(Packet* packet) {
  for (auto& tx : ax25_link_tx) {
    if (tx.packet == packet) return &tx;
  }
  return nullptr;
}

void Dispatcher::finishAx25LinkTx(Packet* packet, bool sent) {
  auto* tx = findAx25LinkTx(packet);
  if (!tx) return;
  auto done = tx->done;
  *tx = {};
  done(sent, (uint32_t)_ms->getMillis());
}

// ZEPHCORE: a late Final can supersede a queued retry. An already started
// transmit keeps its radio lifecycle. A queue deadline preserves its callback.
bool Dispatcher::cancelAx25LinkTx(bool queuedOnly, uint8_t slot) {
  if (slot >= ax25_tx_contexts) return false;
  auto& tx = ax25_link_tx[slot];
  auto* packet = tx.packet;
  if (!packet) return true;
  if (queuedOnly && packet == outbound) return false;
  tx = {};
  for (int i = 0; i < _mgr->getOutboundTotal(); ++i) {
    if (_mgr->getOutboundByIdx(i) == packet) {
      releasePacket(_mgr->removeOutboundByIdx(i));
      break;
    }
  }
  return true;
}

// ZEPHCORE: the AX.25 owner changes only at an idle boundary, independently of MeshCore.
bool Dispatcher::ax25TxIdle() const {
  if (outbound && outbound->isAx25Tx()) return false;
  for (int i = 0; i < _mgr->getOutboundTotal(); ++i) {
    if (_mgr->getOutboundByIdx(i)->isAx25Tx()) return false;
  }
  return true;
}

#endif

// Utility function -- handles the case where millis() wraps around back to zero
//   2's complement arithmetic will handle any unsigned subtraction up to HALF the word size (32-bits in this case)
bool Dispatcher::millisHasNowPassed(uint32_t timestamp) const {
  return (int32_t)((uint32_t)_ms->getMillis() - timestamp) > 0;
}

uint32_t Dispatcher::futureMillis(int millis_from_now) const {
  return (uint32_t)_ms->getMillis() + millis_from_now;
}

}
