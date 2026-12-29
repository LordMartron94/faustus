#include <nexus.h>

#include <faustus.h>

const char *faustus_fault_describe(FaustusFault fault) {
  switch (fault) {
  case FF_NONE:
    return "";
  case FF_LINES_TOO_FEW:
    return "A transaction needs at least two lines.";
  case FF_UNBALANCED:
    return "The lines of a currency do not add up to zero.";
  case FF_AMOUNT_ZERO:
    return "A line has no amount.";
  case FF_CURRENCY_UNKNOWN:
    return "A currency is not known.";
  case FF_ACCOUNT_UNKNOWN:
    return "A line's account is not there.";
  case FF_ACCOUNT_CLOSED:
    return "A closed account takes no new entries.";
  case FF_VIRTUAL_ACCOUNT_MISSING:
    return "A line on a counted account needs a virtual account.";
  case FF_VIRTUAL_ACCOUNT_MISPLACED:
    return "Only a line on a counted account has a virtual account.";
  case FF_VIRTUAL_ACCOUNT_UNKNOWN:
    return "A line's virtual account is not there.";
  case FF_CATEGORY_UNKNOWN:
    return "A line's category is not there.";
  case FF_CATEGORY_MISPLACED:
    return "Only spending and income have a category.";
  case FF_QUANTITY_MISPLACED:
    return "Only a holding has a quantity.";
  case FF_DAY_MISSING:
    return "A transaction needs a date.";
  case FF_DAY_MISPLACED:
    return "Only money in an account has a date of its own.";
  case FF_DAY_FUTURE:
    return "The ledger holds only what has happened: a date is in the future.";
  case FF_VOID_FINAL:
    return "A void transaction does not change.";
  case FF_CHECKED:
    return "A checked transaction changes only by a correction.";
  case FF_NO_MONEY_ACCOUNT:
    return "There is no money account to move it on.";
  case FF_RULE_REFERENCE:
    return "A rule names something that is not there.";
  case FF_PERCENTAGE_OVER:
    return "A layer's percentages are more than 100.";
  case FF_TARGET_MISSING:
    return "A rule fills to a target that is not set.";
  case FF_RHYTHM_INVALID:
    return "A rhythm is not valid.";
  case FF_OVERFLOW:
    return "An amount is too large.";
  case FF_CAPACITY:
    return "There is not enough room for the answer.";
  case FF_CURRENCY_NOT_HELD:
    return "An account does not hold that currency.";
  case FF_CATEGORY_LOOP:
    return "A category cannot be under itself.";
  case FF_CATEGORY_INCOME:
    return "Income and spending categories are separate: one is under a category like itself.";
  case FF_SAME_PLACE:
    return "Money goes from one place to another, not to where it already is.";
  case FF_VIA_PAYS:
    return "A purchase goes through an account other than the one that pays.";
  case FF_NOT_ESTIMATED:
    return "Only an estimated amount is corrected.";
  case FF_ESTIMATE_MISPLACED:
    return "Only money still to leave or arrive is an estimate.";
  case FF_MONEY_LEFT:
    return "The money has left: its account no longer changes.";
  case FF_NOT_PURCHASE:
    return "Only a purchase can be refunded, paid from another account or marked unexpected.";
  case FF_REFUNDED:
    return "It has a refund: void the refund first.";
  case FF_REFUND_FIXED:
    return "A refund is voided and entered again, not changed.";
  case FF_REFUND_OVER:
    return "The refunds would be more than was paid.";
  case FF_STILL_ESTIMATED:
    return "Its amount is still an estimate: refund it once it has been debited.";
  case FF_CORRECTS_LIVE:
    return "What it corrects is missing or still counts.";
  case FF_RULE_AMOUNT:
    return "A bucket's amount and minimum are not below zero.";
  case FF_NOT_OPEN:
    return "Nothing is still to pay of this expected payment.";
  case FF_SETTLE_UNFIT:
    return "That transaction does not pay this schedule: another account, currency or direction.";
  case FF_SETTLE_OVER:
    return "The transaction does not hold that much beside what it already settles.";
  case FF_HOLDING_SHORT:
    return "That is more than is held.";
  case FF_LEFTOVER_CHAIN:
    return "The account leftovers move to must keep its own.";
  case FF_NOT_COUNTED:
    return "A card and the account that pays it are both divided among virtual accounts.";
  case FF_PERIOD_CLOSED:
    return "That period is closed.";
  case FF_PERIOD_RUNNING:
    return "A period is closed once it is over.";
  case FF_RULE_PAST:
    return "A rule changes from the current period or a later one.";
  case FF_DEBT_OVERPAID:
    return "That is more than is owed.";
  case FF_DEBT_UNPAYABLE:
    return "No payment falls in time to repay it by that day.";
  case FF_DRAFT_GONE:
    return "The rule it changes is not there any more.";
  case FF_DRAFT_THERE:
    return "The rule it adds is there already.";
  case FF_REFUND_EARLY:
    return "A refund is not dated before its purchase.";
  case FF_ORDER_PARTS:
    return "The parts add up to the price, and none is due before it was bought.";
  case FF_ORDER_OVER:
    return "That is more than the order has for it.";
  case FF_BILLED_MISPLACED:
    return "A billed amount is in another currency than the money, and goes the same way.";
  case FF_COUNT:
  default:
    NEXUS_PROGRAM_PANIC("faustus: not a fault");
  }

  return "";
}
