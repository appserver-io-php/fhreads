--TEST--
A plain array member is a copy
--FILE--
<?php
class T extends Threaded {
    public $arr = [1];
    public array $typed = ['x' => ['y' => 1]];

    public function modify() {
        $this->arr[] = 2;
        $this->typed['x']['y'] = 2;
    }
}
$t = new T;
$t->modify();
var_dump(count($t->arr), $t->typed['x']['y']);

/* the way to do it */
$arr = $t->arr;
$arr[] = 2;
$t->arr = $arr;
var_dump(count($t->arr));
?>
--EXPECTF--
Notice: Indirect modification of overloaded property T::$arr has no effect in %s on line %d

Notice: Indirect modification of overloaded property T::$typed has no effect in %s on line %d
int(1)
int(1)
int(2)
