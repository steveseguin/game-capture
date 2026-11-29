// Run as a Playwright initialization script on the reload selected by the workflow.
module.exports = function dropFirstAlphaAnnouncement() {
  if (!sessionStorage.getItem('reviewDelayAnnouncement')) return;
  sessionStorage.removeItem('reviewDelayAnnouncement');
  window.reviewAnnouncements = 0;
  const seen = new WeakSet();
  function watch(channel) {
    if (seen.has(channel)) return;
    seen.add(channel);
    channel.addEventListener('message', event => {
      if (typeof event.data !== 'string') return;
      let msg;
      try { msg = JSON.parse(event.data); } catch { return; }
      if (msg?.alpha_send === 'packed-sbs-v1' && ++window.reviewAnnouncements === 1) {
        event.stopImmediatePropagation();
      }
    }, true);
  }
  const setRemote = RTCPeerConnection.prototype.setRemoteDescription;
  RTCPeerConnection.prototype.setRemoteDescription = function (...args) {
    this.addEventListener('datachannel', event => watch(event.channel), { capture: true, once: true });
    return setRemote.apply(this, args);
  };
  const createChannel = RTCPeerConnection.prototype.createDataChannel;
  RTCPeerConnection.prototype.createDataChannel = function (...args) {
    const channel = createChannel.apply(this, args);
    watch(channel);
    return channel;
  };
};
