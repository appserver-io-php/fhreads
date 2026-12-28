--TEST--
shift() returns the first member, also after holes were filled and the store was rebuilt
--FILE--
<?php
/* A plain array does the same operations and must agree at any time. */
mt_srand(7);
$bad = 0;
for ($round = 0; $round < 200; $round++) {
    $t = new Threaded;
    $a = [];
    $next = 0;
    for ($i = 0; $i < 300; $i++) {
        switch (mt_rand(0, 6)) {
            case 0: case 1: $t[] = $i; $a[$next++] = $i; break;
            case 2:
                $value = $t->shift();
                $key = array_key_first($a);
                if ($value !== ($key === null ? null : $a[$key])) $bad++;
                if ($key !== null) unset($a[$key]);
                break;
            case 3:
                $value = $t->pop();
                $key = array_key_last($a);
                if ($value !== ($key === null ? null : $a[$key])) $bad++;
                if ($key !== null) unset($a[$key]);
                break;
            case 4: $k = mt_rand(0, 40); unset($t[$k], $a[$k]); break;
            case 5: $k = mt_rand(0, 40); $t[$k] = "v$i"; $a[$k] = "v$i"; $next = max($next, $k + 1); break;
            case 6: if ($round % 2) { $k = 'k' . mt_rand(0, 9); $t[$k] = $i; $a[$k] = $i; } break;
        }
    }
    if (count($t) !== count($a)) $bad++;
    foreach ([...array_values($a)] as $value) {
        if ($t->shift() !== $value) $bad++;
    }
}
var_dump($bad);

/* the cost does not depend on the length */
function cost($n) {
    $t = new Threaded;
    for ($i = 0; $i < $n; $i++) $t[] = $i;
    $start = hrtime(true);
    for ($i = 0; $i < 2000; $i++) $t->shift();
    return hrtime(true) - $start;
}
$small = min(cost(2000), cost(2000), cost(2000));
$large = min(cost(100000), cost(100000), cost(100000));
var_dump($large < 10 * $small);
?>
--EXPECT--
int(0)
bool(true)
