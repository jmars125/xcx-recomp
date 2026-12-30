"""FrontierNav layouts: the best probe found for every site (docs/save-generator.md, "The map").

Solved with fnsolver by beta382 (https://github.com/beta382/fnsolver at 614cc9509, MIT), a genetic search. None of its
code or data is here, only the answers it gave us. The options were
`-i all_de -n 2000 --bonus-iterations 100 -p 200 -o 300` and

- balanced: `-f ratio 1 1.5 3 --tiebreaker max_mining` (aims for that proportion
  of Miranium, revenue and storage)
- mining: `-f max_effective_mining 2 --tiebreaker max_mining` (the most Miranium two collections bring, as far as the
  storage holds it)
- revenue: `-f max_revenue --tiebreaker max_storage`

`all_de` is every probe a player can own in the Definitive Edition, without combat probes. fnsolver also takes every
unexplored territory near a site as found.
"""

SITES = [*range(101, 122), *range(201, 226), *range(301, 323), *range(401, 421), *range(501, 517)]

# ITM_BeaconList rows: mining, research and booster probes by grade, storage, duplicator
PROBES = {**{'M%d' % n: 1 + n for n in range(1, 11)}, **{'R%d' % n: 13 + n for n in range(1, 7)},
          'B1': 22, 'B2': 23, 'S': 26, 'D': 29}

# One probe per site, in the order of SITES; a line starts with each continent's first site
LAYOUTS = {name: {site: PROBES[code] for site, code in zip(SITES, codes.split(), strict=True)} for name, codes in {
    'balanced': '''
        R6 M5 D R4 B1 S S M10 M9 S M10 D M10 B1 S M8 M8 M8 M8 M8 S
        M8 M8 S D S M8 M8 M8 M7 M9 S B1 M8 R6 R6 R6 M6 R6 M8 R6 R6 R6 R5 M9 R6
        D S S M6 M6 M6 R5 M6 M6 M8 M8 B2 D S D S M10 B1 M8 M9 S M10
        M8 B1 M10 M9 B1 S M9 D M10 M10 M10 M9 S R6 M9 S M10 S S S
        M9 M9 R5 S B2 R4 M10 D D B2 D B2 B2 B2 S S''',
    'mining': '''
        M6 M6 M8 M8 M8 M8 M8 M8 M8 M8 M8 M8 S M8 M8 M8 M8 M8 M8 M8 M8
        M7 D S D M8 M7 M7 S M6 M6 B1 S M5 S S S M8 S S S S M8 M6 S S
        D S S M9 M9 M9 M9 M9 M9 M9 M9 S M9 M6 D S M6 B1 M6 M7 M10 M6
        M10 M10 M8 M10 B2 B1 M10 D D M5 S M10 S B1 M10 D M9 B1 B1 M5
        M10 M10 M10 M10 B2 S S D D B2 D B2 B2 B2 S M8''',
    'revenue': '''
        R3 M4 R6 R6 M6 R6 M5 M4 M8 R2 M1 M8 M8 M7 M2 M9 R2 M2 M2 M8 M10
        M6 M2 M9 M1 M1 M1 M9 M2 M1 M10 M5 R4 R4 R4 M4 D M8 R4 B1 D R6 R6 R1 M2 R6
        M1 M2 M2 M8 M1 R2 R6 M2 M6 M8 M2 B1 D R5 D R6 B1 R6 R4 M4 B1 R1
        M2 R5 M2 R4 B1 R5 M9 D R1 R3 M9 M9 R6 R5 R6 B1 M8 M3 R5 M8
        R5 D B2 D B2 R5 R6 D D B2 D B2 B2 B2 R2 M1''',
}.items()}
