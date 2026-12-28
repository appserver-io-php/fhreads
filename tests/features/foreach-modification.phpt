--TEST--
foreach sees the members that existed when it started
--FILE--
<?php
$t = new Threaded;
$t->merge(['a' => 1, 'b' => 2, 'c' => 3]);

$seen = [];
foreach ($t as $key => $value) {
    $seen[] = $key;
    $t["new $key"] = $value;
    unset($t[$key]);
}
echo implode(' ', $seen), "\n";
echo implode(' ', array_keys(iterator_to_array($t))), "\n";

/* removing everything inside the loop */
foreach ($t as $key => $value) {
    while ($t->shift() !== null);
}
var_dump(count($t));
?>
--EXPECT--
a b c
new a new b new c
int(0)
