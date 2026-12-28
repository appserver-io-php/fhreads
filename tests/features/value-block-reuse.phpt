--TEST--
Memory of overwritten values is used again for values of a similar size only
--FILE--
<?php
/* Neighbours in memory: every second value is replaced by one that is a little
 * longer. If it got a block that is too short, it would damage the value behind. */
class Filler extends Thread {
    public $bad = 0;
    public function __construct(public $store) {}
    public function run() { $this->bad = fill($this->store); }
}
function value(int $i, int $length): string { return str_repeat(chr(65 + $i % 50), $length); }
function fill(Threaded $o): int {
    $bad = 0;
    for ($length = 20; $length < 2500; $length += 1 + ($length >> 5)) {
        for ($i = 0; $i < 40; $i++) $o[$i] = value($i, $length);
        foreach ([1, 7, $length >> 4, $length >> 3, 0] as $more) {
            for ($i = 0; $i < 40; $i += 2) unset($o[$i]);
            for ($i = 0; $i < 40; $i += 2) $o[$i] = $i % 4 ? value($i, $length + $more) : [value($i, $length + $more - 1 & ~1)];
            for ($i = 0; $i < 40; $i++) {
                $v = $o[$i];
                $expect = $i % 2 ? value($i, $length) : ($i % 4 ? value($i, $length + $more) : [value($i, $length + $more - 1 & ~1)]);
                if ($v !== $expect) $bad++;
            }
        }
    }
    return $bad;
}
$o = new Threaded;
echo fill($o), "\n";
/* the blocks of one thread are freed by the other */
$t = new Filler($o); $t->start(); $t->join(); echo $t->bad, "\n";
echo fill($o), "\n";
?>
--EXPECT--
0
0
0
