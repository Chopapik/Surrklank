import { useLaboratoryStore } from '../laboratory/laboratory.store';
import { useServiceStore } from '../service/service.store';
import { useHddStore } from '../hdd/hdd.store';
import { usePlayerStore } from '../player/player.store';
import { useLsmStore } from '../lsm/lsm.store';
import { useCallback, useEffect, useRef } from 'react';
import { useQueryClient } from '@tanstack/react-query';
import { firmwareStatusKey } from '../firmware/firmware.types';
import { useConnectionStore } from './connection.store';
import type { ConnectionAction, ConnectionSnapshot } from './connection.types';
import { parseDeviceSocketMessage } from './deviceSocket.types';

// A single WebSocket carries both connection state and firmware progress.
export function useDeviceSocket() {
  const queryClient = useQueryClient();
  const socketRef = useRef<WebSocket | null>(null);

  useEffect(() => {
    let disposed = false;
    let reconnectTimer: number | undefined;
    let initialStateTimer: number | undefined;
    let pendingConnection: ConnectionSnapshot | null = null;
    let waitingForState = true;

    function receiveConnection(connection: ConnectionSnapshot) {
      const store = useConnectionStore.getState();
      store.setSnapshot(connection);
      if (!waitingForState) {
        store.confirmSnapshot(connection);
        return;
      }

      const stateChanged = pendingConnection?.state !== connection.state;
      pendingConnection = connection;
      const settling = ['unknown', 'scanning', 'connecting'].includes(connection.state);
      if (settling && connection.discovery !== 'unavailable') {
        if (initialStateTimer === undefined) initialStateTimer = window.setTimeout(() => {
          waitingForState = false;
          initialStateTimer = undefined;
          if (pendingConnection) useConnectionStore.getState().confirmSnapshot(pendingConnection);
        }, 1500);
        return;
      }
      // Ignore short startup transitions; later connection loss is immediate.
      if (initialStateTimer !== undefined && !stateChanged) return;
      window.clearTimeout(initialStateTimer);
      initialStateTimer = window.setTimeout(() => {
        waitingForState = false;
        initialStateTimer = undefined;
        if (pendingConnection) useConnectionStore.getState().confirmSnapshot(pendingConnection);
      }, 300);
    }

    function openSocket() {
      const protocol = window.location.protocol === 'https:' ? 'wss' : 'ws';
      const socket = new WebSocket(`${protocol}://${window.location.host}/ws`);
      socketRef.current = socket;

      socket.onmessage = (event: MessageEvent<string>) => {
        if (disposed || socketRef.current !== socket) return;
        const message = parseDeviceSocketMessage(event.data);
        if (!message) return;
        if (message.type === 'laboratory') {
          useLaboratoryStore.getState().receive(message);
          return;
        }
        queryClient.setQueryData(firmwareStatusKey, message.firmware);
        useServiceStore.getState().receive(message.service);
        useLsmStore.getState().receive(message.lsm);
        useHddStore.getState().receive(message.hdd);
        usePlayerStore.getState().receive(message.player);
        receiveConnection(message.connection);
      };

      socket.onclose = () => {
        if (disposed || socketRef.current !== socket) return;
        socketRef.current = null;
        waitingForState = true;
        pendingConnection = null;
        window.clearTimeout(initialStateTimer);
        initialStateTimer = undefined;
        useConnectionStore.getState().socketClosed();
        useLaboratoryStore.getState().disconnected();
        reconnectTimer = window.setTimeout(openSocket, 1000);
      };
    }

    openSocket();
    return () => {
      disposed = true;
      window.clearTimeout(reconnectTimer);
      window.clearTimeout(initialStateTimer);
      const socket = socketRef.current;
      socketRef.current = null;
      socket?.close();
    };
  }, [queryClient]);

  return useCallback((action: ConnectionAction) => {
    const socket = socketRef.current;
    if (socket?.readyState === WebSocket.OPEN) socket.send(JSON.stringify({ action }));
  }, []);
}
