--TEST--
User code drops the last reference to the object that is being accessed
--FILE--
<?php
class P {
    public $a = 1;
    public function __serialize(): array { $GLOBALS['t'] = null; $GLOBALS['fill'] = array_fill(0, 50, str_repeat('x', 200)); return []; }
    public function __unserialize(array $d): void {}
}
class W { public $a = 1; public function __wakeup() { $GLOBALS['t'] = null; } }
class S { public function __toString(): string { $GLOBALS['t'] = null; return 'x'; } }
class T extends Threaded {
    public $any;
    public string $s = '';
    public function __isset($n) { $GLOBALS['t'] = null; return true; }
    public function __get($n) { return 5; }
}
$t = new T; $t->any = new P; var_dump($t);
$t = new T; $t['any'] = new P; var_dump($t);
$t = new T; $t->s = new S; var_dump($t);
$t = new T; $t['s'] = new S; var_dump($t);
$t = new T; var_dump($t->missing ?? 1, $t);
$t = new T; $t->any = [new W]; @$t->any[] = 1; var_dump($t);
$t = new T; $t->any = [new W]; var_dump(count($t['any']), $t);
?>
--EXPECT--
NULL
NULL
NULL
NULL
int(5)
NULL
NULL
int(1)
NULL
