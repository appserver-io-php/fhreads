--TEST--
Threaded::shift() and pop()
--FILE--
<?php
class S extends Threaded {
    public function run() {}
}
$s = new S();
$s[] = "help";
var_dump($s);
var_dump($s->shift());
var_dump($s);
$s[] = "next";
var_dump($s);
var_dump($s->pop());
var_dump($s);

for ($i = 1; $i <= 100; $i++) {
    $s[$i] = $i;
}
var_dump(count($s));
$popped = [];
while (($next = $s->pop())) {
    $popped[] = $next;
}
var_dump($popped === range(100, 1), count($s));

for ($i = 1; $i <= 100; $i++) {
    $s[$i] = $i;
}
$shifted = [];
while (($next = $s->shift())) {
    $shifted[] = $next;
}
var_dump($shifted === range(1, 100), count($s));
var_dump($s->shift(), $s->pop());
?>
--EXPECTF--
object(S)#%d (1) {
  [0]=>
  string(4) "help"
}
string(4) "help"
object(S)#%d (0) {
}
object(S)#%d (1) {
  [1]=>
  string(4) "next"
}
string(4) "next"
object(S)#%d (0) {
}
int(100)
bool(true)
int(0)
bool(true)
int(0)
NULL
NULL
