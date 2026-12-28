--TEST--
++, --, += and .= on properties, += and .= on offsets
--FILE--
<?php
class T extends Threaded {
    public $n = 1;
    public $s = 'a';
}
$t = new T;
var_dump($t->n++, ++$t->n, $t->n--, --$t->n);
$t->n += 10;
$t->n *= 2;
$t->n **= 2;
$t->s .= 'b';
$t['n'] += 1;
$t['s'] .= 'c';
$t['n'] -= 85;
var_dump($t->n, $t->s);

$name = 's';
for ($i = 0; $i < 1000; $i++) {
    $t->$name .= 'x';
}
var_dump(strlen($t->s), count($t));
?>
--EXPECT--
int(1)
int(3)
int(3)
int(1)
int(400)
string(3) "abc"
int(1003)
int(2)
