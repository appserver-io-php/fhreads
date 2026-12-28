--TEST--
Trait aliases (bug #274)
--FILE--
<?php
trait testTrait {
    public function fromTrait($foo) {
        var_dump(__FUNCTION__, $foo);
    }
}

class myThread extends Thread {
    use testTrait { fromTrait as fromTraitAliased; }

    public function run() {
        $this->fromTrait('blah');
        $this->fromTraitAliased('blub');
    }
}

$t = new myThread();
$t->start();
$t->join();
?>
--EXPECT--
string(9) "fromTrait"
string(4) "blah"
string(9) "fromTrait"
string(4) "blub"
