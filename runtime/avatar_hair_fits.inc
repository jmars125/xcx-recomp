// The fit of single hairstyles on top of the gender fit (runtime/avatar_hair.c, fit_bone; docs/character-creator.md).
//
// Male hairs on a female head, every female face. The female skull is wider and reaches further forward than the male
// one, so the stubble layer of these crops and short cuts sat inside it and skin showed. They come larger, a little lower
// and forward. Found by hand on face 7 with the Modify window of the finished feature and looked at on faces 8, 10 and 12
// from the front, the sides and the back. Values: the row, then the scale as a change (0.07 = x1.07), left/right, up/down
// and back/forward in metres and the tilt in degrees about the left/right axis, about the middle of the skull.
static const HairFit male_on_female[] = {
    {26, 0.07, 0, -0.02, 0.01, 4},
    {33, 0.12, 0, -0.012, 0.004, 0},
    {34, 0.10, 0, 0, 0.004, 0},       // a short cut
    {44, 0.09, 0, -0.014, 0.008, -2},
    {45, 0.09, 0, -0.014, 0.01, -1},
    {46, 0.05, 0, -0.012, 0.006, 0},
    {47, 0.08, 0, 0, 0.004, 0},       // a short cut
    {49, 0.14, 0, 0.002, 0.012, 3},
    {50, 0.13, 0, 0, 0.004, 0},
    {53, 0.13, 0, 0, 0.004, 1},
    {54, 0.14, 0, 0, 0.008, 3},
    {55, 0.16, 0, 0.004, 0.012, -4},  // braids: the female forehead is higher and further forward, so they start there
    {56, 0.07, 0, 0, 0.004, 0},       // a short cut
};
