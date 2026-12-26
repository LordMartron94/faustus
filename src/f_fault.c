#include <nexus.h>

#include <faustus.h>

const char *faustus_fault_describe(FaustusFault fault) {
  static const char *const sentences[] = {
      "",
      "A transaction needs at least two lines.",
      "The lines of a currency do not add up to zero.",
      "A line has no amount.",
      "A currency is not known.",
      "A line's account is not there.",
      "A closed account takes no new entries.",
      "A line on a counted account needs a virtual account.",
      "Only a line on a counted account has a virtual account.",
      "A line's virtual account is not there.",
      "A line's category is not there.",
      "Only spending and income have a category.",
      "Only a holding has a quantity.",
      "A transaction needs a date.",
      "Only money in an account has a date of its own.",
      "The ledger holds only what has happened: a date is in the future.",
      "A void transaction does not change.",
      "A checked transaction changes only by a correction.",
      "There is no money account to move it on.",
      "A rule names something that is not there.",
      "A layer's percentages are more than 100.",
      "A rule fills to a target that is not set.",
      "A rhythm is not valid.",
      "An amount is too large.",
      "There is not enough room for the answer.",
      "An account does not hold that currency.",
      "A category cannot be under itself.",
      "Income and spending categories are separate: one is under a category like itself.",
      "Money goes from one place to another, not to where it already is.",
      "A purchase goes through an account other than the one that pays.",
      "Only an estimated amount is corrected.",
      "Only money still to leave or arrive is an estimate.",
      "The money has left: its account no longer changes.",
      "Only a purchase can be refunded or paid from another account.",
      "It has a refund: void the refund first.",
      "A refund is voided and entered again, not changed.",
      "The refunds would be more than was paid.",
      "Its amount is still an estimate: refund it once it has been debited.",
      "What it corrects is missing or still counts.",
      "A bucket's amount and minimum are not below zero.",
      "Nothing is still to pay of this expected payment.",
      "That transaction does not pay this schedule: another account, currency or direction.",
      "The transaction does not hold that much beside what it already settles.",
      "That is more than is held.",
      "The account leftovers move to must keep its own.",
      "A card and the account that pays it are both divided among virtual accounts.",
      "That period is closed.",
      "A period is closed once it is over.",
      "A rule changes from the current period or a later one.",
      "That is more than is owed.",
      "No payment falls in time to repay it by that day.",
  };

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(fault < FF_COUNT, "faustus: not a fault");

  return sentences[fault];
}
