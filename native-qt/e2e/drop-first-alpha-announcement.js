// Skip the receiver's first protocol dispatch on one reload. Hooking the DOM
// message event is too late when the receiver's own listener runs first.
module.exports = function dropFirstAlphaAnnouncement() {
  if (!sessionStorage.getItem('reviewDelayAnnouncement')) return;
  sessionStorage.removeItem('reviewDelayAnnouncement');
  window.reviewAnnouncements = 0;
  const setRemote = RTCPeerConnection.prototype.setRemoteDescription;
  RTCPeerConnection.prototype.setRemoteDescription = function (...args) {
    const receive = window.receiveIncomingPackedAlpha;
    if (typeof receive === 'function') {
      window.receiveIncomingPackedAlpha = function (uuid, message) {
        if (message.alpha_send === 'packed-sbs-v1' && ++window.reviewAnnouncements === 1) return;
        return receive.apply(this, arguments);
      };
      RTCPeerConnection.prototype.setRemoteDescription = setRemote;
    }
    return setRemote.apply(this, args);
  };
};
