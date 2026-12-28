--TEST--
isset() and empty() behave like on standard objects (bug #347)
--FILE--
<?php
class standard {
    public $t_false = false;
    public $t_null = null;
    public $t_emptyStr = "";
    public $t_zero1 = 0;
    public $t_zero2 = 0.0;
    public $t_zero3 = "0";
    public $t_emptyArray = [];
    public $t_notSet;
    public $t_notEmpty = true;
}

class threadedObject extends \Threaded {
    public $t_false = false;
    public $t_null = null;
    public $t_emptyStr = "";
    public $t_zero1 = 0;
    public $t_zero2 = 0.0;
    public $t_zero3 = "0";
    public $t_emptyArray = [];
    public $t_notSet;
    public $t_notEmpty = true;
}

$stdObject = new standard;
$threaded = new threadedObject;

foreach (array_keys(get_object_vars($stdObject)) as $prop) {
    printf("%s: ", $prop);
    var_dump(isset($stdObject->$prop) === isset($threaded->$prop)
        && empty($stdObject->$prop) === empty($threaded->$prop)
        && isset($stdObject->$prop) === isset($threaded[$prop])
        && empty($stdObject->$prop) === empty($threaded[$prop]));
}
?>
--EXPECT--
t_false: bool(true)
t_null: bool(true)
t_emptyStr: bool(true)
t_zero1: bool(true)
t_zero2: bool(true)
t_zero3: bool(true)
t_emptyArray: bool(true)
t_notSet: bool(true)
t_notEmpty: bool(true)
