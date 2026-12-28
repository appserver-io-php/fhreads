--TEST--
__get, __set, __isset and __unset for missing and inaccessible members
--FILE--
<?php
class T extends Thread {
    public $declared = 'declared';
    private $hidden = 'hidden';

    public function __get($name) {
        echo "get $name\n";
        return $name === 'hidden' ? $this->hidden : "virtual $name";
    }
    public function __set($name, $value) {
        echo "set $name\n";
        if ($name === 'hidden') {
            $this->hidden = $value;
        } else {
            $this["_$name"] = $value;
        }
    }
    public function __isset($name) {
        echo "isset $name\n";
        return $name === 'yes';
    }
    public function __unset($name) {
        echo "unset $name\n";
    }

    public function run() {
        use_it($this);
    }
}

function use_it($t) {
    echo $t->declared, "\n";
    $t->declared = 'changed';
    echo $t->missing, "\n", $t->hidden, "\n";
    $t->hidden = 'hidden 2';
    echo $t->hidden, "\n";
    $t->new = 1;
    var_dump($t->_new);
    var_dump(isset($t->yes), isset($t->no), empty($t->yes), isset($t->declared));
    var_dump($t->no ?? 'default');
    unset($t->missing);
}

use_it(new T);
echo "--\n";
$t = new T;
$t->start();
$t->join();
var_dump($t->declared);
?>
--EXPECT--
declared
get missing
virtual missing
get hidden
hidden
set hidden
get hidden
hidden 2
set new
int(1)
isset yes
isset no
isset yes
get yes
bool(true)
bool(false)
bool(false)
bool(true)
isset no
string(7) "default"
unset missing
--
declared
get missing
virtual missing
get hidden
hidden
set hidden
get hidden
hidden 2
set new
int(1)
isset yes
isset no
isset yes
get yes
bool(true)
bool(false)
bool(false)
bool(true)
isset no
string(7) "default"
unset missing
string(7) "changed"
