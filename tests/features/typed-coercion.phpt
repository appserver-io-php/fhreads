--TEST--
Typed members coerce like normal typed properties
--FILE--
<?php
class T extends Threaded {
    public int $int = 0;
    public float $float = 0.0;
    public string $string = '';
    public bool $bool = false;
    public int|string $union = 0;
    public ?int $nullable = 5;
    public iterable $iterable = [];
    public self|null $self = null;
}

$t = new T;
$t->int = "42";
$t->float = 3;
$t->string = 12;
$t->bool = 'yes';
$t->union = 1.0;
$t->nullable = null;
$t->iterable = ['a'];
$t->self = $t;
var_dump($t->int, $t->float, $t->string, $t->bool, $t->union, $t->nullable, $t->iterable, $t->self === $t);
$t['int'] = "7";
var_dump($t->int);
$t->int += "3";
$t->int++;
$t->string .= 3;
var_dump($t->int, $t->string);
$t->self = null;
?>
--EXPECT--
int(42)
float(3)
string(2) "12"
bool(true)
int(1)
NULL
array(1) {
  [0]=>
  string(1) "a"
}
bool(true)
int(7)
int(11)
string(3) "123"
