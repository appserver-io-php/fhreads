--TEST--
__serialize/__unserialize and __sleep/__wakeup are honoured
--FILE--
<?php
class Modern {
    public $keep = 'keep';
    public $drop = 'drop';
    public $restored = false;

    public function __serialize(): array {
        return ['k' => $this->keep . '!'];
    }
    public function __unserialize(array $data): void {
        $this->keep = $data['k'];
        $this->drop = null;
        $this->restored = true;
    }
}

class Legacy {
    public $keep = 'keep';
    public $drop = 'drop';
    public $awake = false;
    private $private = 'private';

    public function __sleep() {
        return ['keep', 'private'];
    }
    public function __wakeup() {
        $this->awake = true;
    }
    public function change() {
        $this->keep = 'changed';
        $this->drop = 'changed';
        $this->private = 'changed private';
        return $this;
    }
    public function dump() {
        var_dump($this->keep, $this->drop, $this->private, $this->awake);
    }
}

$t = new class extends Thread {
    public $modern;
    public $legacy;

    public function run() {
        $m = $this->modern;
        var_dump($m->keep, $m->drop, $m->restored);
        $this->legacy[0]->dump();
    }
};
$modern = new Modern;
$t->modern = $modern;
$t->legacy = [(new Legacy)->change()];
$t->start();
$t->join();
/* the original is untouched */
var_dump($modern->keep, $modern->restored);
?>
--EXPECT--
string(5) "keep!"
NULL
bool(true)
string(7) "changed"
string(4) "drop"
string(15) "changed private"
bool(true)
string(4) "keep"
bool(false)
