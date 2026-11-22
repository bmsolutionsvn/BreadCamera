import { useEffect, useState } from 'react';

import type { EngineClient } from '../api/client';
import { useEngine } from '../api/useEngine';
import { ErrorBlock } from '../components/ErrorBlock';
import { Icon } from '../components/Icon';
import { Modal } from '../components/Modal';
import { Prop } from '../components/Prop';

import { ConfirmDialog } from './ConfirmDialog';

const chars = (s: string) => [...s].length;

// The BreadCamera link BreadCall copies from its room settings:
// https://call.bmsolutions.vn/room/morning-x7#receiver=abcd-efgh
function parseBreadCallLink(text: string): { server: string; room: string; key: string } | null {
  const m = /^(https?:\/\/[^/]+)\/room\/([^/?#]+)#receiver=([^&\s]+)$/i.exec(text.trim());
  if (!m) return null;
  return { server: m[1], room: decodeURIComponent(m[2]), key: decodeURIComponent(m[3]) };
}

type Kind = 'srt' | 'ndi' | 'omt' | 'uvc' | 'decklink' | 'aja' | 'breadcall';

interface DeckLinkDevice {
  index: number;
  name: string;
  hasInput: boolean;
  hasOutput: boolean;
  externalKeying: boolean;
}

interface AjaDevice {
  index: number;
  name: string;
}

export function AddCameraDialog({ client, onClose }: { client: EngineClient; onClose: () => void }) {
  const [name, setName] = useState('');
  const [kind, setKind] = useState<Kind>('srt');
  const [mode, setMode] = useState<'caller' | 'listener'>('caller');
  const [url, setUrl] = useState('');
  const [host, setHost] = useState('');
  const [port, setPort] = useState('9000');
  const [latency, setLatency] = useState('120');
  const [passphrase, setPassphrase] = useState('');
  const [streamId, setStreamId] = useState('');
  const [ndiSources, setNdiSources] = useState<string[]>([]);
  const [ndiSource, setNdiSource] = useState('');
  const [ndiHx, setNdiHx] = useState(false);
  const [omtSources, setOmtSources] = useState<string[]>([]);
  const [omtSource, setOmtSource] = useState('');
  const [devices, setDevices] = useState<{ name: string; id: string }[]>([]);
  const [device, setDevice] = useState('');
  const [decklinkDevices, setDecklinkDevices] = useState<DeckLinkDevice[]>([]);
  const [decklinkDevice, setDecklinkDevice] = useState('');
  const [ajaDevices, setAjaDevices] = useState<AjaDevice[]>([]);
  const [ajaDevice, setAjaDevice] = useState('');
  const [ajaChannel, setAjaChannel] = useState(1);
  const [room, setRoom] = useState('');
  const [key, setKey] = useState('');
  const [server, setServer] = useState('https://call.bmsolutions.vn');
  const [keyEdit, setKeyEdit] = useState<null | { id: string; key: string }>(null);
  const [confirmRemove, setConfirmRemove] = useState<string | null>(null);
  const [serverError, setServerError] = useState('');
  const snap = useEngine(client);
  const usedBy = new Map<string, string>();
  for (const c of snap.show?.cameras ?? [])
    if (c.input.kind === 'uvc' && c.input.params.device) usedBy.set(String(c.input.params.device), c.name);

  const refreshNdi = () => client.request<string[]>('listNdiSources').then(setNdiSources).catch(() => setNdiSources([]));
  const refreshOmt = () => client.request<string[]>('listOmtSources').then(setOmtSources).catch(() => setOmtSources([]));
  const refreshDevices = () =>
    client.request<{ name: string; id: string }[]>('listCaptureDevices').then(setDevices).catch(() => setDevices([]));
  const refreshDeckLink = () =>
    client.request<DeckLinkDevice[]>('listDeckLinkDevices').then(setDecklinkDevices).catch(() => setDecklinkDevices([]));
  const refreshAja = () => client.request<AjaDevice[]>('listAjaDevices').then(setAjaDevices).catch(() => setAjaDevices([]));
  useEffect(() => {
    if (kind === 'ndi') refreshNdi();
    if (kind === 'omt') refreshOmt();
    if (kind === 'uvc') refreshDevices();
    if (kind === 'decklink') refreshDeckLink();
    if (kind === 'aja') refreshAja();
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [kind]);

  const portNum = Number(port);
  const errors = {
    name:
      kind === 'breadcall'
        ? chars(name) > 80
          ? 'Name must be 1 to 80 characters'
          : ''
        : chars(name.trim()) < 1 || chars(name) > 80
          ? 'Name must be 1 to 80 characters'
          : '',
    port: kind === 'srt' && !url && (!Number.isInteger(portNum) || portNum < 1 || portNum > 65535) ? 'Port is a number from 1 to 65535' : '',
    passphrase: kind === 'srt' && passphrase && (passphrase.length < 10 || passphrase.length > 79) ? 'Passphrase is empty or 10 to 79 characters' : '',
    host: kind === 'srt' && mode === 'caller' && !url && !host ? 'Caller mode needs a host or a URL' : '',
    ndi: kind === 'ndi' && !ndiSource ? 'Choose an NDI source' : '',
    omt: kind === 'omt' && !omtSource ? 'Choose an OMT source' : '',
    device: kind === 'uvc' && !device ? 'Choose a device' : '',
    decklinkDevice: kind === 'decklink' && !decklinkDevice ? 'Choose a card' : '',
    aja: kind === 'aja' && !ajaDevice ? 'Choose a card' : '',
    breadcallRoom: kind === 'breadcall' && (room.trim().length < 1 || chars(room) > 200) ? 'Room ID is 1 to 200 characters' : '',
    breadcallKey: kind === 'breadcall' && (key.length < 1 || key.length > 64) ? 'Key is 1 to 64 characters' : '',
    breadcallServer:
      kind === 'breadcall' && (server.length < 1 || server.length > 512 || !/^https?:\/\//.test(server))
        ? 'Server must start with https:// or http://'
        : '',
  };
  const valid = Object.values(errors).every((e) => !e);

  function roomChanged(value: string) {
    const link = parseBreadCallLink(value);
    if (link) {
      setRoom(link.room);
      setKey(link.key);
      setServer(link.server);
    } else {
      setRoom(value);
    }
  }

  async function changeKey(id: string) {
    const next = keyEdit?.key.trim() ?? '';
    if (!next) return;
    try {
      await client.request('updateBreadCallRoom', { id, key: next });
      setKeyEdit(null);
      setServerError('');
    } catch (e) {
      setServerError(e instanceof Error ? e.message : String(e));
    }
  }

  function srtParams() {
    const params: Record<string, unknown> = { mode, latencyMs: Number(latency) || 120 };
    if (url) params.url = url;
    else {
      params.port = portNum;
      if (host) params.host = host;
    }
    if (passphrase) params.passphrase = passphrase;
    if (streamId) params.streamId = streamId;
    return params;
  }

  async function submit() {
    if (kind === 'breadcall') {
      try {
        await client.request('addBreadCallRoom', {
          server: server.trim(),
          room: room.trim(),
          key: key.trim(),
          name: name.trim() || room.trim(),
        });
        onClose();
      } catch (e) {
        setServerError(e instanceof Error ? e.message : String(e));
      }
      return;
    }
    const input =
      kind === 'ndi'
        ? { kind: 'ndi', params: { source: ndiSource, hx: ndiHx } }
        : kind === 'omt'
          ? { kind: 'omt', params: { source: omtSource } }
          : kind === 'uvc'
          ? { kind: 'uvc', params: { device } }
          : kind === 'decklink'
            ? { kind: 'decklink', params: { device: Number(decklinkDevice) } }
            : kind === 'aja'
              ? { kind: 'aja', params: { device: Number(ajaDevice), channel: ajaChannel } }
              : { kind: 'srt', params: srtParams() };
    try {
      await client.request('addCamera', { name: name.trim(), input });
      onClose();
    } catch (e) {
      setServerError(e instanceof Error ? e.message : String(e));
    }
  }

  return (
    <Modal
      title="Add camera"
      onClose={onClose}
      footer={
        <>
          <button className="btn" onClick={onClose}>
            Cancel
          </button>
          <button className="btn primary" disabled={!valid} onClick={submit}>
            <Icon name="plus" size={14} />
            Add camera
          </button>
        </>
      }
    >
      {serverError && <ErrorBlock message={serverError} />}
      <Prop label="Name" hint={name && errors.name ? errors.name : 'Any language works.'}>
        {(id) => <input id={id} className="ctl" autoFocus value={name} onChange={(e) => setName(e.target.value)} aria-invalid={!!name && !!errors.name} />}
      </Prop>
      <Prop label="Input type">
        {(id) => (
          <select id={id} className="ctl" value={kind} onChange={(e) => setKind(e.target.value as Kind)}>
            <option value="srt">SRT</option>
            <option value="ndi">NDI</option>
            <option value="omt">OMT / OMT HX</option>
            <option value="uvc">Device camera</option>
            <option value="decklink">DeckLink (SDI/HDMI)</option>
            <option value="aja">AJA (experimental)</option>
            <option value="breadcall">BreadCall Room</option>
          </select>
        )}
      </Prop>
      {kind === 'ndi' && (
        <Prop label="NDI source" hint={errors.ndi}>
          {(id) => (
            <div className="row-btns">
              <select id={id} className="ctl" value={ndiSource} onChange={(e) => setNdiSource(e.target.value)}>
                <option value="">Choose a source…</option>
                {ndiSources.map((s) => (
                  <option key={s} value={s}>
                    {s}
                  </option>
                ))}
              </select>
              <button className="btn" onClick={refreshNdi}>
                Refresh
              </button>
            </div>
          )}
        </Prop>
      )}
      {kind === 'ndi' && (
        <Prop label="NDI mode" hint="NDI|HX asks the source for its lowest-bandwidth stream; Full uses the whole NDI stream.">
          {(id) => (
            <select id={id} className="ctl" value={ndiHx ? 'hx' : 'full'} onChange={(e) => setNdiHx(e.target.value === 'hx')}>
              <option value="full">Full bandwidth</option>
              <option value="hx">NDI|HX (low bandwidth)</option>
            </select>
          )}
        </Prop>
      )}
      {kind === 'omt' && (
        <Prop label="OMT source" hint={errors.omt || 'Plain OMT and OMT HX both appear here; the mode is detected.'}>
          {(id) => (
            <div className="row-btns">
              <select id={id} className="ctl" value={omtSource} onChange={(e) => setOmtSource(e.target.value)}>
                <option value="">Choose a source…</option>
                {omtSources.map((s) => (
                  <option key={s} value={s}>
                    {s}
                  </option>
                ))}
              </select>
              <button className="btn" onClick={refreshOmt}>
                Refresh
              </button>
            </div>
          )}
        </Prop>
      )}
      {kind === 'uvc' && (
        <Prop label="Device" hint={errors.device || 'Device cameras are video only, no audio.'}>
          {(id) => (
            <div className="row-btns">
              <select id={id} className="ctl" value={device} onChange={(e) => setDevice(e.target.value)}>
                <option value="">Choose a device…</option>
                {devices.map((d) => (
                  <option key={d.id} value={d.id} disabled={usedBy.has(d.id)}>
                    {usedBy.has(d.id) ? d.name + ' (Already used by ' + usedBy.get(d.id) + ')' : d.name}
                  </option>
                ))}
              </select>
              <button className="btn" onClick={refreshDevices}>
                Refresh
              </button>
            </div>
          )}
        </Prop>
      )}
      {kind === 'decklink' && (
        <Prop label="Card" hint={errors.decklinkDevice}>
          {(id) => (
            <div className="row-btns">
              <select id={id} className="ctl" value={decklinkDevice} onChange={(e) => setDecklinkDevice(e.target.value)}>
                <option value="">Choose a card…</option>
                {decklinkDevices
                  .filter((d) => d.hasInput)
                  .map((d) => (
                    <option key={d.index} value={String(d.index)}>
                      {d.index + 1}. {d.name}
                    </option>
                  ))}
              </select>
              <button className="btn" onClick={refreshDeckLink}>
                Refresh
              </button>
            </div>
          )}
        </Prop>
      )}
      {kind === 'aja' && (
        <>
          <Prop label="Card" hint={errors.aja}>
            {(id) => (
              <div className="row-btns">
                <select id={id} className="ctl" value={ajaDevice} onChange={(e) => setAjaDevice(e.target.value)}>
                  <option value="">Choose a card…</option>
                  {ajaDevices.map((d) => (
                    <option key={d.index} value={String(d.index)}>
                      {d.index + 1}. {d.name}
                    </option>
                  ))}
                </select>
                <button className="btn" onClick={refreshAja}>
                  Refresh
                </button>
              </div>
            )}
          </Prop>
          <Prop label="Channel">
            {(id) => (
              <select id={id} className="ctl" value={ajaChannel} onChange={(e) => setAjaChannel(Number(e.target.value))}>
                {[1, 2, 3, 4, 5, 6, 7, 8].map((c) => (
                  <option key={c} value={c}>
                    {c}
                  </option>
                ))}
              </select>
            )}
          </Prop>
          <ErrorBlock severity="warning" message="Experimental — not verified on hardware" />
        </>
      )}
      {kind === 'breadcall' && (
        <>
          <Prop label="Room ID" hint={errors.breadcallRoom || 'The room ID, or paste the BreadCamera link from BreadCall.'}>
            {(id) => <input id={id} className="ctl mono" value={room} onChange={(e) => roomChanged(e.target.value)} />}
          </Prop>
          <Prop label="Key" hint={errors.breadcallKey || 'The receiver key from the room settings.'}>
            {(id) => <input id={id} className="ctl mono" type="password" value={key} onChange={(e) => setKey(e.target.value)} />}
          </Prop>
          <details className="adv">
            <summary>Advanced</summary>
            <Prop label="Server" hint={errors.breadcallServer}>
              {(id) => <input id={id} className="ctl mono" value={server} onChange={(e) => setServer(e.target.value)} />}
            </Prop>
          </details>
          <p className="note">Every guest in the room appears as its own camera. The return feed is never imported.</p>
          {(snap.show?.breadcallRooms ?? []).length > 0 && (
            <div className="src-list">
              <div className="k">BreadCall rooms</div>
              {(snap.show?.breadcallRooms ?? []).map((r) => (
                <div className="orow" key={r.id}>
                  <div className="o-main">
                    <div className="n">{r.name}</div>
                    <div className="m">
                      {r.room} · {r.server}
                    </div>
                  </div>
                  {keyEdit?.id === r.id ? (
                    <>
                      <input
                        className="ctl mono"
                        aria-label="New key"
                        value={keyEdit.key}
                        onChange={(e) => setKeyEdit({ id: r.id, key: e.target.value })}
                      />
                      <button className="btn" onClick={() => changeKey(r.id)}>
                        Save key
                      </button>
                    </>
                  ) : (
                    <button className="btn" onClick={() => setKeyEdit({ id: r.id, key: '' })}>
                      Change key
                    </button>
                  )}
                  <button className="btn ghost-danger" onClick={() => setConfirmRemove(r.id)}>
                    Remove room…
                  </button>
                </div>
              ))}
            </div>
          )}
        </>
      )}
      {kind === 'srt' && (
        <>
          <Prop label="Mode">
            {(id) => (
              <select id={id} className="ctl" value={mode} onChange={(e) => setMode(e.target.value as 'caller' | 'listener')}>
                <option value="caller">Caller (BreadCamera dials out)</option>
                <option value="listener">Listener (waits for the source)</option>
              </select>
            )}
          </Prop>
          {mode === 'caller' && <Prop label="URL" hint="Paste the feed URL from BreadCall.">{(id) => <input id={id} className="ctl mono" value={url} placeholder="srt://host:port" onChange={(e) => setUrl(e.target.value)} />}</Prop>}
          {!url && (
            <>
              {mode === 'caller' && <Prop label="Host" hint={errors.host}>{(id) => <input id={id} className="ctl mono" value={host} onChange={(e) => setHost(e.target.value)} />}</Prop>}
              <Prop label="Port" hint={errors.port}>{(id) => <input id={id} className="ctl mono" inputMode="numeric" value={port} onChange={(e) => setPort(e.target.value)} />}</Prop>
            </>
          )}
          <Prop label="Latency (ms)">{(id) => <input id={id} className="ctl mono" type="number" value={latency} onChange={(e) => setLatency(e.target.value)} />}</Prop>
          <Prop label="Passphrase" hint={errors.passphrase || 'Optional, stored encrypted.'}>{(id) => <input id={id} className="ctl" type="password" value={passphrase} onChange={(e) => setPassphrase(e.target.value)} />}</Prop>
          <Prop label="Stream ID">{(id) => <input id={id} className="ctl mono" value={streamId} onChange={(e) => setStreamId(e.target.value)} />}</Prop>
        </>
      )}
      {confirmRemove && (
        <ConfirmDialog
          title="Remove room?"
          body="Removes the room and its guest cameras."
          confirm="Remove room"
          onCancel={() => setConfirmRemove(null)}
          onConfirm={async () => {
            await client.request('removeBreadCallRoom', { id: confirmRemove }).catch(() => {});
            setConfirmRemove(null);
          }}
        />
      )}
    </Modal>
  );
}
