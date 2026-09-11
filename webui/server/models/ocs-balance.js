const mongoose = require('mongoose');
const Schema = mongoose.Schema;
require('mongoose-long')(mongoose);

const OcsBalance = new Schema({
  imsi: { $type: String, unique: true, required: true },
  data_total: Schema.Types.Long,
  data_used: Schema.Types.Long,
  data_reserved: Schema.Types.Long,
  data_available: Schema.Types.Long,
  voice_total: Schema.Types.Long,
  voice_used: Schema.Types.Long,
  voice_reserved: Schema.Types.Long,
  voice_available: Schema.Types.Long,
  sms_total: Schema.Types.Long,
  sms_used: Schema.Types.Long,
  sms_available: Schema.Types.Long,
  version: Schema.Types.Long,
  updated_at: Date
}, { typeKey: '$type' });

module.exports = mongoose.model('OcsBalance', OcsBalance, 'ocs_balances');
