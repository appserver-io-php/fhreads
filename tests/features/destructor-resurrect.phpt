--TEST--
An object stored again by its own destructor
--FILE--
<?php
class Phoenix extends Threaded {
    public $name = 'phoenix';
    public $grave;
    public function __construct($grave) { $this->grave = $grave; }
    public function __destruct() {
        echo "destruct\n";
        $this->grave['saved'] = $this;
    }
}
$grave = new Threaded;
$p = new Phoenix($grave);
unset($p);
var_dump($grave['saved']->name);
$grave['saved']->grave = null;
unset($grave['saved']);
echo "end\n";
?>
--EXPECT--
destruct
string(7) "phoenix"
end
