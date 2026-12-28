# SPDX-License-Identifier: GPL-3.0-only
from contextlib import ExitStack
import copy
import json
from pathlib import Path
import struct
import tempfile
import threading
import unittest
from unittest.mock import patch
import benchmark as b
from test_direct import report


class FakeDAC:
    def __init__(self):
        self.values = b.profile(8)
        self.values["bands"][0] = [3125, -205, 1250, 1, 2]
        self.writes = []
        self.closed = False

    def device(self):
        return self

    def open_path(self, path):
        self.closed = False

    def close(self):
        self.closed = True

    def write(self, data):
        assert len(data)==65 and data[0]==0
        cmd = data[1:]
        op = cmd[1]
        self.writes.append(op)
        x = self.values
        a = bytearray(64)
        a[:3] = bytes([1, op|128, cmd[2]])
        if op == 1:
            for i,k in ((4,"eq"),(13,"width"),(15,"feed"),(17,"bass"),(19,"limiter"),(21,"balance")):
                a[i] = x[k]
            struct.pack_into("<h",a,10,x["pre"])
        elif op == 5:
            a[20],a[21]=3*x["direct"],1
        elif op == 2:
            a[4] = cmd[3]
            freq,*rest = x["bands"][cmd[3]]
            struct.pack_into("<hHBBI",a,9,*rest,freq)
        elif op == 3:
            assert cmd[14] == 1
            x["bands"][cmd[3]] = [struct.unpack_from("<I",cmd,15)[0],*struct.unpack_from("<hHBB",cmd,8)]
        elif op == 6:
            x["pre"] = struct.unpack_from("<h",cmd,3)[0]
        else:
            key={4:"eq",7:"width",8:"feed",9:"bass",10:"limiter",12:"balance",13:"direct"}[op]
            x[key]=cmd[3]
        self.reply=a
        return 65

    def read(self,n,timeout):
        return self.reply


class FakePort:
    def Serial(self,*args,**kwargs):
        return self

    def __enter__(self):
        self.closed=False
        return self

    def __exit__(self,*args):
        self.closed=True

    def reset_input_buffer(self):
        pass


class BenchmarkTests(unittest.TestCase):
    def setUp(self):
        self.dac=FakeDAC()
        self.before=copy.deepcopy(self.dac.values)
        self.port=FakePort()
        self.session=b.Session()
        stack=ExitStack()
        self.addCleanup(stack.close)
        folder=Path(stack.enter_context(tempfile.TemporaryDirectory()))
        stack.enter_context(patch.multiple(b,FOLDER=folder,BACKUP=folder/"backup.json"))
        stack.enter_context(patch.object(b,"devices",return_value=({"path":b"mock"},"COM1")))
        stack.enter_context(patch.object(b,"drivers",return_value=(self.dac,None,self.port)))

    def stream(self,reader,log):
        n=0
        while True:
            n+=1
            if reader.stage is not None:
                b.edit(reader.control,reader.stage,n)
            yield report(n,perf="1",irq_count=2000,irq_sum_us=500000,irq_window_us=300,
                         cpu0=12,cpu1=51,temp_centi=2500,clips=0,dma_late=0,fw="test",preset_id=8,
                         direct=3*self.dac.values["direct"],dsp_config_swaps=self.dac.writes.count(3)+self.dac.writes.count(4))

    def test_both_plans(self):
        for mode in ("short","full"):
            with patch.object(b,"records",self.stream),patch.object(b,"FRESH_SECONDS",0):
                self.session.run(mode)
            view=self.session.view()
            self.assertEqual(view["verdict"],"PASS",view["message"])
            self.assertEqual(len(view["results"]),12)
            self.assertFalse(b.BACKUP.exists())
            self.assertEqual(self.before,self.dac.values)
            self.assertTrue(self.port.closed and self.dac.closed)
            self.assertTrue(max(self.dac.writes)<16)

    def test_usb_changes_during_setup_and_measurement(self):
        def reopened(reader, log):
            for row in self.stream(reader, log):
                if row["iteration"] in (2,4):
                    row["usb_events"] = ("USB set_interface itf=1 alt=0 pcm_bits=0",
                                         "USB set_interface itf=1 alt=1 pcm_bits=24")
                yield row

        with patch.object(b,"records",reopened), patch.object(b,"FRESH_SECONDS",0):
            self.session.run("short")
        view = self.session.view()
        self.assertEqual(view["verdict"], "REVIEW")
        self.assertIn("USB control change", view["message"])
        self.assertIn("USB control change", view["results"][0]["notes"])
        self.assertEqual(self.before, self.dac.values)

    def test_pcm_restart_during_edits(self):
        def restarted(reader, log):
            for row in self.stream(reader, log):
                if reader.stage == 10:
                    row["direct_run"] += 1
                yield row

        with patch.object(b,"records",restarted), patch.object(b,"FRESH_SECONDS",0):
            self.session.run("short")
        view = self.session.view()
        self.assertEqual(view["verdict"], "REVIEW", view["message"])
        self.assertIn("PCM verification restarted", view["results"][10]["notes"])
        self.assertEqual(self.before, self.dac.values)

    def test_exit_mid_run(self):
        started=threading.Event()
        def run(control,port,short,check,update,log,before_edit):
            before_edit()
            control.apply(b.profile(0))
            started.set()
            self.session.stop.wait(3)
            check()
        with patch.object(b,"measure",run):
            self.assertTrue(self.session.start("short"))
            self.assertTrue(started.wait(2))
            self.assertFalse(self.session.start("full"))
            self.session.close()
        self.assertEqual(self.session.view()["verdict"],"STOPPED")
        self.assertTrue(self.port.closed and self.dac.closed)
        self.assertFalse(self.session.worker.is_alive())
        self.assertEqual(self.before,self.dac.values)
        self.assertFalse(b.BACKUP.exists())

    def test_unplug_then_recover(self):
        def unplug(control,port,short,check,update,log,before_edit):
            before_edit()
            control.apply(b.profile(0))
            control.apply=lambda *_: (_ for _ in ()).throw(OSError("unplugged"))
            raise OSError("unplugged")
        with patch.object(b,"measure",unplug):
            self.session.run("full")
        self.assertEqual(json.loads(b.BACKUP.read_text()),self.before)
        self.assertFalse(self.session.start("short"))
        self.session.run("recover")
        self.assertEqual(self.before,self.dac.values)
        self.assertFalse(b.BACKUP.exists())

    def test_bad_format_no_writes(self):
        with patch.object(b,"records",return_value=iter([report(1,bits=16,perf="1",irq_count=100,dma_late=0)])),patch.object(b,"FRESH_SECONDS",0):
            self.session.run("full")
        self.assertEqual(self.session.view()["verdict"],"INCOMPLETE")
        self.assertIn("24-bit",self.session.view()["message"])
        self.assertTrue(set(self.dac.writes)<={1,2,5})
        self.assertFalse(b.BACKUP.exists())
