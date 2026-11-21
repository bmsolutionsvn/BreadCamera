import { fireEvent, render, screen, waitFor } from '@testing-library/react';

import { EngineClient } from '../api/client';
import { FakeWs } from '../test/fakeWs';
import { AddCameraDialog } from './AddCameraDialog';

function client() {
  FakeWs.all = [];
  const c = new EngineClient('ws://x', (u) => new FakeWs(u) as unknown as WebSocket);
  c.connect();
  FakeWs.last.open();
  return c;
}

test('NDI cameras pick a discovered source', async () => {
  const c = client();
  render(<AddCameraDialog client={c} onClose={() => {}} />);
  fireEvent.change(screen.getByLabelText('Name'), { target: { value: 'Khách mời' } });
  fireEvent.change(screen.getByLabelText('Input type'), { target: { value: 'ndi' } });
  const list = FakeWs.last.sent.map((s) => JSON.parse(s)).find((r) => r.cmd === 'listNdiSources');
  FakeWs.last.receive({ id: list.id, ok: true, result: ['STUDIO (vMix - Output 1)'] });
  await waitFor(() => expect(screen.getByRole('option', { name: 'STUDIO (vMix - Output 1)' })).toBeInTheDocument());
  fireEvent.change(screen.getByLabelText('NDI source'), { target: { value: 'STUDIO (vMix - Output 1)' } });
  fireEvent.click(screen.getByRole('button', { name: 'Add camera' }));
  const add = FakeWs.last.sent.map((s) => JSON.parse(s)).find((r) => r.cmd === 'addCamera');
  expect(add.args).toEqual({ name: 'Khách mời', input: { kind: 'ndi', params: { source: 'STUDIO (vMix - Output 1)', hx: false } } });
});

test('a BreadCall room asks for Room ID and Key only, with the server under Advanced', () => {
  const c = client();
  render(<AddCameraDialog client={c} onClose={() => {}} />);
  fireEvent.change(screen.getByLabelText('Input type'), { target: { value: 'breadcall' } });
  expect(screen.getByLabelText('Room ID')).toBeInTheDocument();
  expect(screen.getByLabelText('Key')).toBeInTheDocument();
  expect(screen.queryByLabelText('Room URL')).toBeNull();
  expect(screen.queryByLabelText('Token')).toBeNull();
  expect(screen.queryByLabelText('Slot')).toBeNull();
  expect(screen.getByText('Advanced')).toBeInTheDocument();
  expect(screen.getByLabelText('Server')).toHaveValue('https://call.bmsolutions.vn');
});

test('pasting a BreadCall link fills the room, key and server', () => {
  const c = client();
  render(<AddCameraDialog client={c} onClose={() => {}} />);
  fireEvent.change(screen.getByLabelText('Input type'), { target: { value: 'breadcall' } });
  fireEvent.change(screen.getByLabelText('Room ID'), {
    target: { value: 'https://call.bmsolutions.vn/room/morning-x7#receiver=abcd-efgh' },
  });
  expect(screen.getByLabelText('Room ID')).toHaveValue('morning-x7');
  expect(screen.getByLabelText('Key')).toHaveValue('abcd-efgh');
  expect(screen.getByLabelText('Server')).toHaveValue('https://call.bmsolutions.vn');
});

test('a BreadCall room is sent to addBreadCallRoom with the room as its default name', async () => {
  const c = client();
  render(<AddCameraDialog client={c} onClose={() => {}} />);
  fireEvent.change(screen.getByLabelText('Input type'), { target: { value: 'breadcall' } });
  fireEvent.change(screen.getByLabelText('Room ID'), { target: { value: 'morning-x7' } });
  fireEvent.change(screen.getByLabelText('Key'), { target: { value: 'abcd-efgh' } });
  fireEvent.click(screen.getByRole('button', { name: 'Add camera' }));
  const add = FakeWs.last.sent.map((s) => JSON.parse(s)).find((r) => r.cmd === 'addBreadCallRoom');
  expect(add.args).toEqual({
    server: 'https://call.bmsolutions.vn',
    room: 'morning-x7',
    key: 'abcd-efgh',
    name: 'morning-x7',
  });
});

test('a refused BreadCall key shows the server error inline', async () => {
  const c = client();
  render(<AddCameraDialog client={c} onClose={() => {}} />);
  fireEvent.change(screen.getByLabelText('Input type'), { target: { value: 'breadcall' } });
  fireEvent.change(screen.getByLabelText('Room ID'), { target: { value: 'morning-x7' } });
  fireEvent.change(screen.getByLabelText('Key'), { target: { value: 'wrong-key' } });
  fireEvent.click(screen.getByRole('button', { name: 'Add camera' }));
  const add = FakeWs.last.sent.map((s) => JSON.parse(s)).find((r) => r.cmd === 'addBreadCallRoom');
  FakeWs.last.receive({
    id: add.id,
    ok: false,
    error: { code: 'breadcall-key', message: 'Wrong room ID or key. Check them in BreadCall room settings.' },
  });
  expect(await screen.findByText(/Wrong room ID or key/)).toBeInTheDocument();
});

test('the BreadCall form says every guest appears and the return feed never does', () => {
  const c = client();
  render(<AddCameraDialog client={c} onClose={() => {}} />);
  fireEvent.change(screen.getByLabelText('Input type'), { target: { value: 'breadcall' } });
  expect(
    screen.getByText('Every guest in the room appears as its own camera. The return feed is never imported.'),
  ).toBeInTheDocument();
});

test('the room source list offers Change key and Remove room', async () => {
  FakeWs.all = [];
  const c = new EngineClient('ws://x', (u) => new FakeWs(u) as unknown as WebSocket);
  c.connect();
  FakeWs.last.open();
  FakeWs.last.receive({
    type: 'snapshot',
    state: {},
    show: {
      schemaVersion: 1,
      settings: { rate: '60/1', holdMs: 5000, slatePath: '' },
      cameras: [],
      breadcallRooms: [
        { id: 'r1', name: 'Studio', server: 'https://call.bmsolutions.vn', room: 'morning-x7', key: { set: true } },
      ],
    },
  });
  render(<AddCameraDialog client={c} onClose={() => {}} />);
  fireEvent.change(screen.getByLabelText('Input type'), { target: { value: 'breadcall' } });
  expect(screen.getByText('Studio')).toBeInTheDocument();

  fireEvent.click(screen.getByRole('button', { name: 'Change key' }));
  fireEvent.change(screen.getByLabelText('New key'), { target: { value: 'new-key' } });
  fireEvent.click(screen.getByRole('button', { name: 'Save key' }));
  const upd = FakeWs.last.sent.map((s) => JSON.parse(s)).find((r) => r.cmd === 'updateBreadCallRoom');
  expect(upd.args).toEqual({ id: 'r1', key: 'new-key' });

  fireEvent.click(screen.getByRole('button', { name: 'Remove room…' }));
  expect(screen.getByText('Removes the room and its guest cameras.')).toBeInTheDocument();
  fireEvent.click(screen.getByRole('button', { name: 'Remove room' }));
  const rem = FakeWs.last.sent.map((s) => JSON.parse(s)).find((r) => r.cmd === 'removeBreadCallRoom');
  expect(rem.args).toEqual({ id: 'r1' });
});

test('a built-in or USB camera is picked by device id', async () => {
  const deviceId = '\\\\?\\usb#vid_04f2';
  const c = client();
  render(<AddCameraDialog client={c} onClose={() => {}} />);
  fireEvent.change(screen.getByLabelText('Name'), { target: { value: 'Laptop' } });
  fireEvent.change(screen.getByLabelText('Input type'), { target: { value: 'uvc' } });
  const list = FakeWs.last.sent.map((s) => JSON.parse(s)).find((r) => r.cmd === 'listCaptureDevices');
  FakeWs.last.receive({ id: list.id, ok: true, result: [{ name: 'Integrated Camera', id: deviceId }] });
  await waitFor(() => expect(screen.getByRole('option', { name: 'Integrated Camera' })).toBeInTheDocument());
  fireEvent.change(screen.getByLabelText('Device'), { target: { value: deviceId } });
  fireEvent.click(screen.getByRole('button', { name: 'Add camera' }));
  const add = FakeWs.last.sent.map((s) => JSON.parse(s)).find((r) => r.cmd === 'addCamera');
  expect(add.args.input).toEqual({ kind: 'uvc', params: { device: deviceId } });
});

test('a capture device another camera uses is disabled and named', async () => {
  const usedId = '\\\\?\\usb#vid_0fd9';
  FakeWs.all = [];
  const c = new EngineClient('ws://x', (u) => new FakeWs(u) as unknown as WebSocket);
  c.connect();
  FakeWs.last.open();
  FakeWs.last.receive({
    type: 'snapshot',
    state: {},
    show: {
      schemaVersion: 1,
      settings: { rate: '60000/1001', resolution: '1920x1080', holdMs: 5000, slatePath: '' },
      cameras: [{ id: 'a', name: 'Camera A', input: { kind: 'uvc', params: { device: usedId } }, outputs: [] }],
    },
  });
  render(<AddCameraDialog client={c} onClose={() => {}} />);
  fireEvent.change(screen.getByLabelText('Input type'), { target: { value: 'uvc' } });
  const list = FakeWs.last.sent.map((s) => JSON.parse(s)).find((r) => r.cmd === 'listCaptureDevices');
  FakeWs.last.receive({ id: list.id, ok: true, result: [
    { name: 'Cam Link 4K', id: usedId },
    { name: 'FaceTime HD', id: '\\\\?\\usb#vid_04f2' },
  ] });
  const used = await screen.findByRole('option', { name: 'Cam Link 4K (Already used by Camera A)' });
  expect((used as HTMLOptionElement).disabled).toBe(true);
  expect(screen.getByRole('option', { name: 'FaceTime HD' })).not.toBeDisabled();
});

test('the capture input type is called "Device camera"', () => {
  const c = client();
  render(<AddCameraDialog client={c} onClose={() => {}} />);
  expect(screen.getByRole('option', { name: 'Device camera' })).toBeInTheDocument();
  expect(screen.queryByRole('option', { name: 'USB or built-in camera' })).toBeNull();
});
