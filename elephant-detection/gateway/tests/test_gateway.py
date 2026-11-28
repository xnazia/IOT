import json
import sys
import tempfile
import unittest
from datetime import datetime, timezone
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parents[1] / 'src'))
from gateway_logger import connect_db, store_event, validate_event, on_message_factory
from dashboard_api import make_dashboard

BOOT = 'deadbeefcafebabe'
def ev(seq, kind, **changes):
    intrusion = kind == 'intrusion_started'
    val = dict(schema_version=2, event_id=f'node-01-{BOOT}-{seq}', node_id='node-01',
               boot_id=BOOT, sequence=seq, event_type=kind, uptime_ms=1000*seq,
               pir_motion=intrusion or kind=='pir_motion_started',
               distance_cm=86.4 if intrusion else None,
               distance_valid=intrusion, intrusion=intrusion)
    val.update(changes)
    return val

class TestGateway(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.db=connect_db(Path(self.temp.name)/'test.sqlite3')
    def tearDown(self):
        self.db.close()
        self.temp.cleanup()
    def test_five_events_and_dashboard(self):
        for i,typ in enumerate(('node_started','pir_motion_started','pir_motion_ended',
                                 'intrusion_started','intrusion_cleared'),1):
            self.assertTrue(store_event(self.db,ev(i,typ),'elephant/node-01/events'))
        result=make_dashboard(self.db,now=datetime.now(timezone.utc))
        self.assertEqual(len(result['events']),5)
        self.assertEqual(len(result['nodes']),1)
        self.assertEqual(len([e for e in result['events'] if e['type']=='alert']),1)
    def test_duplicate_ack(self):
        item=ev(1,'intrusion_started')
        class Client:
            def __init__(self):self.messages=[]
            def publish(self,*args,**kwargs):
                self.messages.append((args,kwargs));return type('Info',(),{'rc':0})()
        class Msg:
            topic='elephant/node-01/events'
            payload=json.dumps(item).encode('utf-8')
        client=Client();receive=on_message_factory(self.db)
        receive(client,None,Msg());receive(client,None,Msg())
        self.assertEqual(self.db.execute('SELECT COUNT(*) FROM events').fetchone()[0],1)
        self.assertEqual(len(client.messages),2)
        self.assertEqual(client.messages[0][0],('elephant/node-01/ack',item['event_id']))
    def test_duplicate_collision_rejected(self):
        item=ev(1,'node_started');store_event(self.db,item,'elephant/node-01/events')
        with self.assertRaisesRegex(ValueError,'collision'):
            store_event(self.db,dict(item,uptime_ms=99),'elephant/node-01/events')
    def test_invalid_event_rejected(self):
        with self.assertRaises(ValueError):validate_event(ev(1,'node_started'),'elephant/other/events')
        with self.assertRaises(ValueError):validate_event(ev(1,'intrusion_started',pir_motion=False),'elephant/node-01/events')
        with self.assertRaises(ValueError):validate_event(ev(1,'node_started',distance_valid=True),'elephant/node-01/events')
    def test_dashboard_ack_is_separate(self):
        item=ev(1,'intrusion_started');store_event(self.db,item,'elephant/node-01/events')
        self.db.execute('UPDATE events SET operator_acknowledged=1 WHERE event_id=?',(item['event_id'],));self.db.commit()
        out=make_dashboard(self.db)['events'][0]
        self.assertTrue(out['acknowledged'])

    def test_telemetry_updates_node(self):
        class Client:
            def publish(self,*args,**kwargs):
                raise AssertionError("telemetry must not receive ACK")
        class Msg:
            topic='elephant/node-01/telemetry'
            payload=json.dumps(dict(node_id='node-01',pir_motion=True,
                    distance_cm=33.5,distance_valid=True,intrusion=True,
                    uptime_ms=8800)).encode()
        on_message_factory(self.db)(Client(),None,Msg())
        out=make_dashboard(self.db)
        self.assertEqual(out['nodes'][0]['id'], 'node-01')
        self.assertTrue(out['nodes'][0]['pir'])
        self.assertEqual(out['nodes'][0]['distanceCm'],33.5)

    def test_bad_message_has_no_ack_and_no_insert(self):
        class Client:
            def __init__(self): self.messages=[]
            def publish(self,*args,**kwargs): self.messages.append(args)
        class Msg:
            topic='elephant/node-01/events'
            payload=b'{invalid json'
        client=Client()
        on_message_factory(self.db)(client,None,Msg())
        self.assertFalse(client.messages)
        self.assertEqual(self.db.execute('SELECT COUNT(*) FROM events').fetchone()[0],0)

    def test_status_offline(self):
        class Msg:
            topic='elephant/node-01/status'
            payload=b'offline'
        on_message_factory(self.db)(object(),None,Msg())
        nodes=make_dashboard(self.db)['nodes']
        self.assertEqual(nodes[0]['status'],'offline')

if __name__ == '__main__':unittest.main()
