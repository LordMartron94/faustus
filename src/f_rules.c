/*
Rule changes: which period one made today applies from, and the rules of any
period, from the current ones and the changes.
*/
#include <nexus.h>

#include <faustus.h>

/* The rules being laid over, each kind in a list of its own. */
typedef struct FaustusRulesLists {
  NexusDataList *layers;
  NexusDataList *buckets;
  NexusDataList *targets;
  NexusDataList *leftovers;
} FaustusRulesLists;

FaustusFault faustus_rules_from(const FaustusPeriodRule *rules, uint32 rule_count, FaustusDay day, FaustusDay today, FaustusDay *out_from) {
  FaustusPeriod current;
  FaustusPeriod asked;
  FaustusFault  fault = faustus_period_containing(rules, rule_count, today, &current);

  if (fault != FF_NONE) {
    return fault;
  }

  asked = current;

  if (day != FAUSTUS_DAY_NONE) {
    fault = faustus_period_containing(rules, rule_count, day, &asked);
  }

  if (fault != FF_NONE) {
    return fault;
  }

  if (asked.first < current.first) {
    return FF_RULE_PAST;
  }

  *out_from = asked.first;

  return FF_NONE;
}

/* Where the element whose ID is at `offset` stands; the list's length when it is not there. */
static uint_large f_rules_find(const NexusDataList *list, uint_large offset, NexusUUID id) {
  uint_large length = nexus_data_list_length_get(list);
  uint_large index;

  for (index = 0u; index < length; index++) {
    const byte *each = (const byte *)nexus_data_list_at_const(list, index);

    if (nexus_uint128_compare(*(const NexusUUID *)(const void *)(each + offset), id)) {
      break;
    }
  }

  return index;
}

/* Puts the element in the place of the one with its ID, or takes that one out for NULL. */
static void f_rules_put(NexusDataList *list, uint_large offset, NexusUUID id, const void *element) {
  uint_large at = f_rules_find(list, offset, id);

  if (at == nexus_data_list_length_get(list)) {
    if (element != NULL) {
      (void)nexus_data_list_append(list, element);
    }
  } else if (element != NULL) {
    nexus_memory_bytes_copy(element, nexus_data_list_at(list, at), nexus_data_list_element_size_get(list));
  } else {
    nexus_data_list_remove(list, at, NULL);
  }
}

/* Turns the rule of one side of a change into that of the other. */
static void f_rules_change(const FaustusRulesLists *lists, FaustusRuleKind kind, const FaustusRuleState *old, const FaustusRuleState *made) {
  switch (kind) {
  case FRK_LAYER:
    f_rules_put(lists->layers, NEXUS_OFFSETOF(FaustusLayer, id), old->id, made->is_there ? &made->layer : NULL);

    break;
  case FRK_BUCKET:
    f_rules_put(lists->buckets, NEXUS_OFFSETOF(FaustusBucket, id), old->id, made->is_there ? &made->bucket : NULL);

    break;
  case FRK_GOAL:
    f_rules_put(lists->targets, NEXUS_OFFSETOF(FaustusTarget, virtual_account), old->id,
                made->is_there && made->target.amount != 0 ? &made->target : NULL);
    f_rules_put(lists->leftovers, NEXUS_OFFSETOF(FaustusLeftoverRule, virtual_account), old->id,
                made->is_there && made->leftover.rule != FL_DEFAULT ? &made->leftover : NULL);

    break;
  case FRK_COUNT:
  default:
    NEXUS_PROGRAM_PANIC("faustus: not a kind of rule");
  }
}

static int32 f_rules_order_compare(const void *left, const void *right, void *user_data) {
  const FaustusRuleChange *first  = *(const FaustusRuleChange *const *)left;
  const FaustusRuleChange *second = *(const FaustusRuleChange *const *)right;

  (void)user_data;

  if (first->from != second->from) {
    return first->from < second->from ? -1 : 1;
  }

  return first->order < second->order ? -1 : (int32)(first->order > second->order);
}

static NexusDataList *f_rules_list(NexusDataArena *arena, const void *elements, uint32 count, uint_large size, uint_large room) {
  NexusDataList *list = nexus_data_list_create_in_arena(arena, size, room);
  uint32         index;

  for (index = 0u; index < count; index++) {
    (void)nexus_data_list_append(list, (const byte *)elements + (index * size));
  }

  return list;
}

static const void *f_rules_array(const NexusDataList *list, uint32 *out_count) {
  *out_count = (uint32)nexus_data_list_length_get(list);

  return *out_count == 0u ? NULL : nexus_data_list_at_const(list, 0u);
}

void faustus_rules_at(NexusDataArena *arena, const FaustusRules *now, const FaustusRuleChange *changes, uint32 change_count, FaustusDay first,
                      FaustusRules *out_rules) {
  FaustusRulesLists         lists;
  const FaustusRuleChange **ordered =
      (const FaustusRuleChange **)nexus_data_arena_allocate(arena, ((uint_large)change_count + 1u) * NEXUS_SIZEOF(*ordered));
  uint_large room  = (uint_large)change_count + 1u;
  uint32     count = 0u;
  uint32     index;

  lists.layers    = f_rules_list(arena, now->layers, now->layer_count, NEXUS_SIZEOF(FaustusLayer), now->layer_count + room);
  lists.buckets   = f_rules_list(arena, now->buckets, now->bucket_count, NEXUS_SIZEOF(FaustusBucket), now->bucket_count + room);
  lists.targets   = f_rules_list(arena, now->targets, now->target_count, NEXUS_SIZEOF(FaustusTarget), now->target_count + room);
  lists.leftovers = f_rules_list(arena, now->leftovers, now->leftover_count, NEXUS_SIZEOF(FaustusLeftoverRule), now->leftover_count + room);

  for (index = 0u; index < change_count; index++) {
    ordered[index] = &changes[index];
  }

  if (change_count > 1u) {
    NexusDataArray order = nexus_data_array_view_create((void *)ordered, NEXUS_SIZEOF(*ordered), change_count);

    nexus_data_array_sort(&order, f_rules_order_compare, NULL);
  }

  /* The later ones are taken back first, the latest of all before any other. */
  for (count = change_count; count > 0u; count--) {
    const FaustusRuleChange *change = ordered[count - 1u];

    if (change->applied && change->from > first) {
      f_rules_change(&lists, change->kind, &change->after, &change->before);
    }
  }

  for (index = 0u; index < change_count; index++) {
    const FaustusRuleChange *change = ordered[index];

    if (!change->applied && change->from <= first) {
      f_rules_change(&lists, change->kind, &change->before, &change->after);
    }
  }

  *out_rules           = *now;
  out_rules->layers    = (const FaustusLayer *)f_rules_array(lists.layers, &out_rules->layer_count);
  out_rules->buckets   = (const FaustusBucket *)f_rules_array(lists.buckets, &out_rules->bucket_count);
  out_rules->targets   = (const FaustusTarget *)f_rules_array(lists.targets, &out_rules->target_count);
  out_rules->leftovers = (const FaustusLeftoverRule *)f_rules_array(lists.leftovers, &out_rules->leftover_count);
}
