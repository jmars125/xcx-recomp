// Bigger Item Stacks (runtime/stack_size.c, the mod stack-size): how many of one item a stack holds.
#pragma once
#include <stdint.h>

#define STACK_SIZE_GAME 99u    // the game's own
#define STACK_SIZE_MAX 255u    // an entry's count is 8 bits; one more would run into the "junk" flag above it
#define STACK_SIZE_MATERIAL 26u   // the item type of materials, the only thing the Material Market sells

int rt_stack_size_available(void);                       // this game build has the hooks (the 2.0.0 update)
uint32_t stack_size_of(uint32_t type);                   // the most of one item of this item type the bag takes now
uint32_t stack_size_seen(uint32_t type, uint32_t count); // recomp/stack_size.py: the count the game's 99 check is given
uint32_t stack_size_most(uint32_t type, uint32_t limit); // the same for the limit the Material Market's list reads
// the quantity box (recomp/stack_size.py)
uint32_t stack_size_box_most(uint32_t held);     // the 99 its room to buy is counted from
uint32_t stack_size_box_held(uint32_t held);     // the count its check after a purchase is given
void stack_size_trade(int adding);               // 1: the game adds copies a Trade was paid for; 0: done
uint32_t stack_size_box_step(uint32_t mode, uint32_t amount, uint32_t column, uint32_t most, int down, uint32_t next);
