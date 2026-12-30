"""The places of the map, landmarks and FrontierNav sites among them, and the regions they belong to.

Every place has a 1-bit flag `flg`, on when it is found. The region flag of a zone that has places is on exactly
when one of them is found: no exception in 54 real saves of 7 players.
"""
from gameconst import REGION_FLAG

LOCATIONS, KIND = 'D12FB959', '9912952C'
LOCATION_MENU, MENU_ROW, MENU_ZONE = '06FBB0CF', '9759C6FA', '554A58C8'     # a place's zone is in its menu row
# Places that are nowhere on the maps (no trigger box); none of those 54 saves has them
UNPLACED = {363, 399, 400, 409, 410, 419, 420, 429, 430, 439, 440, 453, 454, 459}


def places(tables):
    """The rows of the places a player can find, each with its `zone`."""
    menu = tables.by_id(LOCATION_MENU)
    return [dict(r, zone=menu[r[MENU_ROW]][MENU_ZONE]) for r in tables.rows(LOCATIONS, ['flg'])
            if r['flg'] and r[MENU_ROW] in menu and r['_id'] not in UNPLACED]


def mark_regions(st, found_in):
    """Discover the region of every place found in the state; found_in: the rows of places()."""
    for p in found_in:
        if st.flags.get((1, p['flg'])):
            st.flags[(1, REGION_FLAG + p['zone'])] = 1


NEW_LA_HEXES = tuple('SEG_Terminal%d' % n for n in (1001, 1101, 1201, 1301, 1401, 5000))    # its districts, barracks
NEW_LA_SHOWN = 3002     # the story value from which every real save shows all of them; up to 2007 none does


def show_new_la(st, tables):
    """Show New LA's hexes on the map when the story is there."""
    if st.story >= NEW_LA_SHOWN:
        st.flags.update({(1, r['flg_open']): 1 for t in NEW_LA_HEXES for r in tables.rows(t, ['flg_open'])})
