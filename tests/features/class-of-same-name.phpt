--TEST--
Different classes of the same name in two threads
--FILE--
<?php
class W extends Thread {
    public $in;
    public function __construct($in) { $this->in = $in; }
    public function run() {
        eval('enum E: string { const A = "not a case"; case B = "b"; }
            class D extends Threaded { public int $n = 1; }
            class Same extends Threaded { public $n = "mine"; }');
        foreach (['e', 'd'] as $name) {
            try {
                var_dump($this->in[$name]);
            } catch (RuntimeException $x) {
                echo $x->getMessage(), "\n";
            }
        }
        var_dump($this->in['same']->n, (new Same)->n);
    }
}
eval('enum E: string { case A = "a"; }
    class D extends Threaded { public string $n = "text"; }
    class Same extends Threaded { public $n = "yours"; }');
$in = new Threaded;
$in['e'] = E::A;
$in['d'] = new D;
$in['same'] = new Same;
$w = new W($in);
$w->start(PTHREADS_INHERIT_NONE);
$w->join();
?>
--EXPECT--
fhreads cannot find the case E::A
fhreads found a different class named D in this thread
string(5) "yours"
string(4) "mine"
