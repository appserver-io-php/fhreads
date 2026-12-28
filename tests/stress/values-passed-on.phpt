--TEST--
Threads pass strings and arrays on to each other, all of them stay intact
--FILE--
<?php
/* Every value contains what is needed to check it. The threads read them several
 * times, store them elsewhere and overwrite them all the time, so shared copies
 * are used again, blocks move from thread to thread and are reused there. */
function make(int $i): array {
    $c = chr(97 + $i % 26);
    return ['n' => $i, "key$i" => $c, 'text' => str_repeat($c, 200 + $i % 5000), 'list' => range($i, $i + $i % 60),
        'rows' => [['id' => $i, 'name' => "name$i"], ['id' => $i + 1, 'name' => "name$i"]]];
}
class Passer extends Thread {
    public $bad = 0; public $seen = 0;
    public function __construct(public $slots, public $me) {}
    public function run() {
        $slots = $this->slots; $bad = $seen = 0;
        mt_srand($this->me);
        for ($i = 0; $i < 6000; $i++) {
            $a = $slots["a" . mt_rand(0, 7)];
            if ($a !== make($a['n'])) $bad++; else $seen++;
            $s = $slots["s" . mt_rand(0, 7)];
            if ($s !== str_repeat($s[0], strlen($s))) $bad++;
            switch ($i % 4) {
                case 0: $slots["a" . mt_rand(0, 7)] = $a; $slots["s" . mt_rand(0, 7)] = $s; break;
                case 1: $n = make($i * 7 + $this->me); $slots["a" . mt_rand(0, 7)] = $n; $slots["s" . mt_rand(0, 7)] = $n['text']; break;
                case 2: $a['text'][0] = '?'; $s[3] = '?'; break; /* only a copy */
                case 3: $slots->queue[] = $a; $b = $slots->queue->shift(); if ($b && $b !== make($b['n'])) $bad++; break;
            }
        }
        $this->bad = $bad; $this->seen = $seen;
    }
}
class Slots extends Threaded { public $queue; }
$slots = new Slots; $slots->queue = new Threaded;
for ($i = 0; $i < 8; $i++) { $slots["a$i"] = make($i); $slots["s$i"] = str_repeat(chr(65 + $i), 300 * ($i + 1)); }
$threads = [];
for ($i = 0; $i < 6; $i++) { $threads[] = $t = new Passer($slots, $i); $t->start(); }
$bad = $seen = 0;
foreach ($threads as $t) { $t->join(); $bad += $t->bad; $seen += $t->seen; }
var_dump($bad, $seen);
?>
--EXPECT--
int(0)
int(36000)
