--TEST--
Private member of a parent class used in a thread (bug #48)
--FILE--
<?php
class parentClass {
    private $var;

    public function __construct() {
        var_dump($this->var);
    }
}

class childClass extends parentClass {}

class clientThread extends Thread {
    public function run() {
        $objChild = new childClass();
    }
}

$objClientThread = new clientThread();
$objClientThread->start();
$objClientThread->join();
?>
--EXPECT--
NULL
