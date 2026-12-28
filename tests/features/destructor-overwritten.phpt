--TEST--
Overwriting, removing, shifting and popping release objects
--FILE--
<?php
class D extends Threaded {
    public $name;
    public function __construct($name) { $this->name = $name; }
    public function __destruct() { echo "~{$this->name}\n"; }
}
$t = new Threaded;
$t->a = new D('overwritten');
$t->a = 1;
$t->b = new D('unset');
unset($t->b);
$t[] = new D('shifted');
$t->shift();
echo "a was first\n";
$t->shift();
$t[] = new D('popped');
$t->pop();
$t->list = [new D('in array')];
$t->list = null;
$t->nested = new Threaded;
$t->nested->x = new D('nested');
$t->nested = null;
$t->merge(['m' => new D('merged')]);
$t->chunk(10);
$t->last = new D('last');
unset($t);
echo "end\n";
?>
--EXPECT--
~overwritten
~unset
a was first
~shifted
~popped
~in array
~nested
~merged
~last
end
