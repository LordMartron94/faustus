#include <nexus.h>

#include "../faustus.h"

/*
What a transaction's lines in the order's currency add up to on the pay-later account, or on Due later.
The ledger's check keeps a transaction's amounts far inside 64 bits.
*/
static FaustusAmount f_order_sum(const FaustusOrder *order, const FaustusTransaction *transaction, boolean is_due_later) {
  FaustusAmount sum = 0;
  uint32        index;

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];
    boolean            is_counted;

    is_counted = line->account_kind == FAK_MONEY && line->currency == order->currency && nexus_uint128_compare(line->account, order->account);

    if (is_due_later) {
      is_counted = is_counted && nexus_uint128_compare(line->virtual_account, faustus_ledger_due_later_id());
    }

    if (is_counted) {
      sum += line->amount;
    }
  }

  return sum;
}

/* What a refund's lines pay back to money accounts other than the pay-later one. */
static FaustusAmount f_order_paid_back(const FaustusOrder *order, const FaustusTransaction *refund) {
  FaustusAmount sum = 0;
  uint32        index;

  for (index = 0u; index < refund->line_count; index++) {
    const FaustusLine *line = &refund->lines[index];

    if (line->account_kind == FAK_MONEY && !nexus_uint128_compare(line->account, order->account)) {
      sum += line->amount;
    }
  }

  return sum;
}

/* Puts a part among those sorted by their due day, after the ones of the same day. */
static void f_order_part_insert(FaustusOrderPartState *parts, uint32 count, FaustusDay due, FaustusAmount amount, boolean is_fee) {
  uint32 at;

  for (at = count; at > 0u; at--) {
    if (parts[at - 1u].due <= due) {
      break;
    }

    parts[at] = parts[at - 1u];
  }

  parts[at].due       = due;
  parts[at].amount    = amount;
  parts[at].paid      = 0;
  parts[at].returned  = 0;
  parts[at].owed      = 0;
  parts[at].set_aside = 0;
  parts[at].fee       = is_fee;
}

/* Takes from what is left of a sum what fits in `room`. */
static FaustusAmount f_order_take(FaustusAmount *left, FaustusAmount room) {
  FaustusAmount taken = *left < room ? *left : room;

  *left -= taken;

  return taken;
}

/*
Deals returns, payments and what is set aside over parts sorted by their due day. The returns that cover fees are
dealt first, over every part, the last first; the others over the agreed parts, the last first, and only what is
left of them over the fees.
*/
static void f_order_part_fill(const FaustusOrderState *state, FaustusOrderPartState *parts, uint32 count) {
  FaustusAmount covering  = state->covering;
  FaustusAmount returned  = state->returned - state->covering;
  FaustusAmount paid      = state->paid;
  FaustusAmount set_aside = state->owed - state->unset;
  uint32        index;

  for (index = count; index > 0u; index--) {
    parts[index - 1u].returned = f_order_take(&covering, parts[index - 1u].amount);
  }

  for (index = count; index > 0u; index--) {
    FaustusOrderPartState *part = &parts[index - 1u];

    if (!part->fee) {
      part->returned += f_order_take(&returned, part->amount - part->returned);
    }
  }

  for (index = count; index > 0u; index--) {
    FaustusOrderPartState *part = &parts[index - 1u];

    part->returned += f_order_take(&returned, part->amount - part->returned);
  }

  for (index = 0u; index < count; index++) {
    FaustusOrderPartState *part = &parts[index];

    part->paid      = f_order_take(&paid, part->amount - part->returned);
    part->owed      = part->amount - part->returned - part->paid;
    part->set_aside = f_order_take(&set_aside, part->owed);
  }
}

FaustusFault faustus_order_parts_check(const FaustusOrderPart *parts, uint32 part_count, FaustusAmount amount, FaustusDay day) {
  FaustusAmount sum = 0;
  uint32        index;

  for (index = 0u; index < part_count; index++) {
    if (parts[index].amount <= 0 || parts[index].due < day || !nexus_int64_add(sum, parts[index].amount, &sum)) {
      return FF_ORDER_PARTS;
    }
  }

  return part_count > 0u && sum == amount ? FF_NONE : FF_ORDER_PARTS;
}

FaustusFault faustus_order_state(const FaustusOrder *order, const FaustusOrderPart *parts, uint32 part_count, const FaustusOrderEntry *entries,
                                 uint32 entry_count, FaustusOrderState *out_state, FaustusOrderPartState *out_parts, uint32 capacity,
                                 uint32 *out_count) {
  FaustusOrderState state       = {0, 0, 0, 0, 0, 0, 0};
  FaustusAmount     due_later   = 0; /* what the lines on Due later add up to */
  FaustusAmount     planned     = 0;
  FaustusAmount     paid_back   = 0; /* by returns, to other accounts */
  boolean           is_bought   = FALSE;
  boolean           is_followed = FALSE; /* some other transaction of it counts */

  uint32 fee_count = 0u;
  uint32 count     = 0u;
  uint32 index;

  *out_count = 0u;

  for (index = 0u; index < entry_count; index++) {
    const FaustusTransaction *transaction = entries[index].transaction;
    FaustusAmount             amount;
    boolean                   is_added = TRUE;

    if ((transaction->flags & FAUSTUS_TRANSACTION_VOID) != 0u) {
      continue;
    }

    amount = f_order_sum(order, transaction, FALSE);
    due_later += f_order_sum(order, transaction, TRUE);
    is_bought   = is_bought || entries[index].kind == FOE_PURCHASE;
    is_followed = is_followed || entries[index].kind != FOE_PURCHASE;

    switch (entries[index].kind) {
    case FOE_PURCHASE:
      is_added = nexus_int64_add(state.total, -amount, &state.total);
      break;
    case FOE_FEE:
      is_added = nexus_int64_add(state.fees, -amount, &state.fees);
      fee_count++;
      break;
    case FOE_PAYMENT:
      is_added = nexus_int64_add(state.paid, amount, &state.paid);
      break;
    case FOE_RETURN:
    case FOE_RETURN_COVERS_FEES:
      is_added = nexus_int64_add(state.returned, amount, &state.returned);

      if (is_added && entries[index].kind == FOE_RETURN_COVERS_FEES) {
        is_added = nexus_int64_add(state.covering, amount, &state.covering);
      }

      paid_back += f_order_paid_back(order, transaction);
      break;
    case FOE_SET_ASIDE:
      break;
    case FOE_COUNT:
    default:
      NEXUS_PROGRAM_PANIC("faustus: not an order entry");
    }

    if (!is_added) {
      return FF_OVERFLOW;
    }
  }

  state.owed = state.total;

  if (!nexus_int64_add(state.owed, state.fees, &state.owed)) {
    return FF_OVERFLOW;
  }

  if (state.paid > state.owed || state.returned > state.owed - state.paid) {
    return FF_ORDER_OVER;
  }

  state.owed -= state.paid + state.returned;
  state.unset = -due_later;

  if (state.unset < 0 || state.unset > state.owed || (!is_bought && is_followed) || paid_back > state.paid) {
    return FF_ORDER_OVER;
  }

  if (is_bought) {
    for (index = 0u; index < part_count; index++) {
      if (parts[index].amount <= 0 || !nexus_int64_add(planned, parts[index].amount, &planned)) {
        return FF_ORDER_PARTS;
      }
    }

    if (planned != state.total) {
      return FF_ORDER_PARTS;
    }
  }

  *out_state = state;
  *out_count = is_bought ? part_count + fee_count : 0u;

  if (*out_count > capacity) {
    return FF_CAPACITY;
  }

  if (!is_bought) {
    return FF_NONE;
  }

  for (index = 0u; index < part_count; index++) {
    f_order_part_insert(out_parts, count, parts[index].due, parts[index].amount, FALSE);
    count++;
  }

  for (index = 0u; index < entry_count; index++) {
    const FaustusTransaction *transaction = entries[index].transaction;

    if (entries[index].kind == FOE_FEE && (transaction->flags & FAUSTUS_TRANSACTION_VOID) == 0u) {
      f_order_part_insert(out_parts, count, transaction->day, -f_order_sum(order, transaction, FALSE), TRUE);
      count++;
    }
  }

  f_order_part_fill(&state, out_parts, count);

  return FF_NONE;
}

void faustus_order_purchase_lines(const FaustusOrder *order, FaustusAmount amount, boolean set_aside, NexusUUID category, FaustusDay day,
                                  FaustusLine *out_lines) {
  NexusUUID holder = set_aside ? order->virtual_account : faustus_ledger_due_later_id();

  NEXUS_PROGRAM_PRECONDITION(amount > 0, "faustus: a purchase is of an amount above zero");

  out_lines[0] = faustus_ledger_line_money(order->account, holder, order->currency, -amount, day);
  out_lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), category, order->currency, amount);
}

FaustusFault faustus_order_set_aside_lines(const FaustusOrder *order, const FaustusOrderState *state, FaustusAmount amount, FaustusDay day,
                                           FaustusLine *out_lines) {
  NEXUS_PROGRAM_PRECONDITION(amount > 0, "faustus: money is set aside in an amount above zero");

  if (amount > state->unset) {
    return FF_ORDER_OVER;
  }

  out_lines[0] = faustus_ledger_line_money(order->account, order->virtual_account, order->currency, -amount, day);
  out_lines[1] = faustus_ledger_line_money(order->account, faustus_ledger_due_later_id(), order->currency, amount, day);

  return FF_NONE;
}

FaustusFault faustus_order_pay_lines(const FaustusOrder *order, const FaustusAccount *paying, const FaustusOrderState *state, FaustusAmount amount,
                                     FaustusDay day, FaustusLine *out_lines, uint32 *out_count) {
  NexusUUID     holder;
  FaustusAmount released; /* of what was set aside */
  FaustusAmount unset;
  uint32        count = 0u;

  NEXUS_PROGRAM_PRECONDITION(amount > 0, "faustus: a payment is of an amount above zero");

  if (nexus_uint128_compare(paying->id, order->account)) {
    return FF_SAME_PLACE;
  }

  if (amount > state->owed) {
    return FF_ORDER_OVER;
  }

  holder   = paying->counted ? order->virtual_account : nexus_identity_uuid_nil();
  released = state->owed - state->unset < amount ? state->owed - state->unset : amount;
  unset    = amount - released;

  out_lines[count] = faustus_ledger_line_money(paying->id, holder, order->currency, -amount, day);
  count++;

  if (released > 0) {
    out_lines[count] = faustus_ledger_line_money(order->account, order->virtual_account, order->currency, released, day);
    count++;
  }

  if (unset > 0) {
    out_lines[count] = faustus_ledger_line_money(order->account, faustus_ledger_due_later_id(), order->currency, unset, day);
    count++;
  }

  *out_count = count;

  return FF_NONE;
}

/* What refunds that count have paid back to accounts other than the pay-later one. */
static FaustusAmount f_order_refunds_paid_back(const FaustusOrder *order, const FaustusTransaction *purchase, const FaustusTransaction *linked,
                                               uint32 linked_count) {
  FaustusAmount sum = 0;
  uint32        other;

  for (other = 0u; other < linked_count; other++) {
    const FaustusTransaction *earlier = &linked[other];

    if ((earlier->flags & FAUSTUS_TRANSACTION_VOID) == 0u && nexus_uint128_compare(earlier->refunds, purchase->id)) {
      sum += f_order_paid_back(order, earlier);
    }
  }

  return sum;
}

FaustusFault faustus_order_return_lines(const FaustusOrder *order, const FaustusTransaction *purchase, const FaustusTransaction *linked,
                                        uint32 linked_count, const FaustusAccount *account, const FaustusOrderState *state, FaustusAmount amount,
                                        FaustusDay moved, FaustusLine *out_lines, uint32 capacity, uint32 *out_count) {
  NexusDataArena arena;

  /* The categories' split, taken from the ledger. */
  FaustusAccount split_into = *account;
  FaustusLine   *split;
  uint32         split_capacity = purchase->line_count + 1u;
  uint32         split_count    = 0u;

  FaustusAmount unset; /* what it takes off Due later */
  FaustusAmount held;  /* what goes to the order's virtual account, or to none */
  boolean       is_taken_off = nexus_uint128_compare(account->id, order->account);

  FaustusFault fault;
  uint32       count = 0u;
  uint32       index;

  NEXUS_PROGRAM_PRECONDITION(amount > 0, "faustus: a refund is of an amount above zero");

  if (amount > (is_taken_off ? state->owed : state->paid - f_order_refunds_paid_back(order, purchase, linked, linked_count))) {
    return FF_ORDER_OVER;
  }

  unset = 0;

  if (is_taken_off) {
    unset = state->unset < amount ? state->unset : amount;
  }

  held = amount - unset;

  /*
  The ledger splits over the categories. As into an account that is not counted it gives one money line,
  which the ones below replace.
  */
  split_into.counted = FALSE;
  nexus_data_arena_initialize(&arena);
  split = (FaustusLine *)nexus_data_arena_allocate(&arena, (uint_large)split_capacity * NEXUS_SIZEOF(*split));
  fault = faustus_ledger_refund_lines(purchase, linked, linked_count, &split_into, amount, moved, split, split_capacity, &split_count);

  if (fault == FF_NONE) {
    *out_count = split_count - 1u + (unset > 0 ? 1u : 0u) + (held > 0 ? 1u : 0u);
    fault      = *out_count > capacity ? FF_CAPACITY : FF_NONE;
  }

  if (fault == FF_NONE && unset > 0) {
    out_lines[count] = faustus_ledger_line_money(account->id, faustus_ledger_due_later_id(), order->currency, unset, moved);
    count++;
  }

  if (fault == FF_NONE && held > 0) {
    NexusUUID holder = account->counted ? order->virtual_account : nexus_identity_uuid_nil();

    out_lines[count] = faustus_ledger_line_money(account->id, holder, order->currency, held, moved);
    count++;
  }

  for (index = 0u; fault == FF_NONE && index < split_count; index++) {
    if (split[index].account_kind == FAK_OUTSIDE) {
      out_lines[count] = split[index];
      count++;
    }
  }

  nexus_data_arena_release(&arena);

  return fault;
}

FaustusFault faustus_order_commitments(const FaustusOrder *order, const FaustusOrderPartState *parts, uint32 part_count,
                                       FaustusSchedule *out_schedules, FaustusCommitment *out_commitments, uint32 capacity, uint32 *out_count) {
  FaustusDay last  = FAUSTUS_DAY_NONE;
  uint32     count = 0u;

  uint32 index;

  for (index = 0u; index < part_count; index++) {
    FaustusAmount      lacking = parts[index].owed - parts[index].set_aside;
    FaustusSchedule   *schedule;
    FaustusCommitment *commitment;

    if (lacking <= 0) {
      continue;
    }

    /* Two parts of one day are one bill: a schedule's occurrence is named by its ID and day. */
    if (count > 0u && parts[index].due == last) {
      if (count <= capacity) {
        out_schedules[count - 1u].amount += lacking;
      }

      continue;
    }

    last = parts[index].due;
    count++;

    if (count > capacity) {
      continue;
    }

    schedule   = &out_schedules[count - 1u];
    commitment = &out_commitments[count - 1u];

    schedule->id              = order->id;
    schedule->party           = nexus_identity_uuid_nil();
    schedule->account         = order->account;
    schedule->to_account      = nexus_identity_uuid_nil();
    schedule->virtual_account = order->virtual_account;
    schedule->category        = nexus_identity_uuid_nil();

    schedule->rhythm.start = parts[index].due;
    schedule->rhythm.every = 1u;
    schedule->rhythm.unit  = FRU_DAYS;

    schedule->amount    = lacking;
    schedule->currency  = order->currency;
    schedule->end       = FAUSTUS_DAY_NONE;
    schedule->count     = 1u;
    schedule->shift     = FWS_NONE;
    schedule->estimated = FALSE;
    schedule->income    = FALSE;
    schedule->repays    = FALSE;

    commitment->schedule    = schedule;
    commitment->prices      = NULL;
    commitment->kept        = NULL;
    commitment->price_count = 0u;
    commitment->kept_count  = 0u;
    commitment->since       = parts[index].due;
  }

  *out_count = count;

  return count > capacity ? FF_CAPACITY : FF_NONE;
}
